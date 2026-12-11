#include "BattleRunner.h"
#include <string>

RunResult BattleRunner::run(BattleEngine& engine, Army& a, Army& b, std::mt19937& logRng, BattleMode mode,
                            int turn, const std::function<void(int)>& onTurn,
                            const std::function<void(int)>& onSave, BattleTurnHistory* history, BattleSession* session, SaveData* data) {
    auto activeMode = [&] { return history && history->reviewing ? BattleMode::Manual : mode; };
    auto save = [&]() -> std::optional<TurnAction> {
        try {
            if (onSave) onSave(turn);
        } catch (const ViewSessionHistory& request) {
            return request.redo ? TurnAction::RedoSession : TurnAction::UndoSession;
        }
        return std::nullopt;
    };
    auto changeMode = [&](TurnAction action) {
        const auto next = action == TurnAction::Automatic ? BattleMode::Automatic : BattleMode::Manual;
        if (history) history->reviewing = false;
        if (next != mode) {
            BattleModeCommand command{mode, next};
            command.execute(mode);
            if (history) history->record(command);
        }
    };
    ui_.setBattleProgress(turn, activeMode());
    ui_.showArmies(a, b);
    while (!engine.finished()) {
        ui_.setTurnHistory(history && history->previous(), history && history->next());
        const auto action = ui_.waitForTurn(activeMode());
        if (action == TurnAction::Exit || action == TurnAction::UndoSession || action == TurnAction::RedoSession)
            return {false, turn, mode, action};
        if (action == TurnAction::Automatic || action == TurnAction::Manual) {
            changeMode(action);
            ui_.setBattleProgress(turn, activeMode());
            continue;
        }
        if (action == TurnAction::Save) {
            if (const auto request = save()) return {false, turn, mode, *request};
            continue;
        }
        if (action == TurnAction::Column || action == TurnAction::Triple || action == TurnAction::Wall) {
            if (!session || !data || !history) continue;
            const auto formation = action == TurnAction::Column ? Formation::Column :
                action == TurnAction::Triple ? Formation::Triple : Formation::Wall;
            if (a.formation() == formation && b.formation() == formation) continue;
            SharedFormationCommand command(*session, *data, formation);
            command.execute(*session, *data);
            history->record(command);
            if (onTurn) onTurn(turn);
            ui_.showArmies(a, b);
            continue;
        }
        const bool repeat = action == TurnAction::Redo;
        if (action == TurnAction::Undo || repeat) {
            const auto* entry = !history ? nullptr : repeat ? history->next() : history->previous();
            if (!entry) continue;
            if (const auto* setting = std::get_if<BattleModeCommand>(entry)) {
                if (repeat) {
                    setting->redo(mode);
                    history->didRedo();
                } else {
                    setting->undo(mode);
                    history->didUndo();
                }
                history->reviewing = false;
                ui_.setBattleProgress(turn, mode);
                continue;
            }
            if (const auto* formation = std::get_if<SharedFormationCommand>(entry)) {
                if (!session || !data) continue;
                if (repeat) {
                    formation->redo(*session, *data);
                    history->didRedo();
                } else {
                    formation->undo(*session, *data);
                    history->didUndo();
                }
                if (onTurn) onTurn(turn);
                ui_.showArmies(a, b);
                continue;
            }
            if (!repeat) return {false, turn, mode, TurnAction::Undo};
        }
        BattleTurnCommand command = repeat ? std::get<BattleTurnCommand>(*history->next())
            : BattleTurnCommand{turn, std::make_shared<const std::mt19937>(logRng), {}};
        const auto events = repeat ? command.redo(engine, logRng) : command.execute(engine);
        // A setting chosen during playback still takes effect immediately. Record
        // it at the checkpoint so a partially presented turn never enters history.
        std::vector<BattleModeCommand> playbackModes;
        TurnAction interruption = TurnAction::Exit;
        // A calculated turn becomes a checkpoint only after its playback finishes.
        // During playback saves use the previous fully presented turn.
        struct HandlerScope {
            UserInterface& ui;
            ~HandlerScope() {
                ui.setPlaybackHandler({});
            }
        } handlerScope{ui_};
        ui_.setPlaybackHandler([&](TurnAction request) {
            if (request == TurnAction::Exit || request == TurnAction::UndoSession || request == TurnAction::RedoSession) {
                interruption = request;
                return false;
            }
            if (request == TurnAction::Save) {
                if (const auto navigation = save()) {
                    interruption = *navigation;
                    return false;
                }
            } else if (request == TurnAction::Automatic || request == TurnAction::Manual) {
                BattleModeCommand setting{mode, request == TurnAction::Automatic ? BattleMode::Automatic : BattleMode::Manual};
                if (setting.before != setting.after) playbackModes.push_back(setting);
                setting.execute(mode);
                if (history) history->reviewing = false;
                ui_.setBattleProgress(turn + 1, activeMode());
            }
            return true;
        });
        try {
            ui_.showEvents(events, logRng);
        } catch (const PlaybackStopped&) {
            logRng = *command.phrases;
            if (history) for (const auto& setting : playbackModes) history->record(setting);
            return {false, turn, mode, interruption};
        }
        ui_.setPlaybackHandler({});
        if (history) {
            command.journal = std::make_shared<const std::vector<BattleJournalEntry>>(ui_.takeTurnJournal());
            if (repeat && playbackModes.empty()) history->replaceRedo(std::move(command));
            else {
                for (const auto& setting : playbackModes) history->record(setting);
                history->record(std::move(command));
            }
        }
        ++turn;
        if (session) session->turn = turn;
        if (onTurn)
            onTurn(turn);
        ui_.message("Ход завершён. Состав армий:");
        ui_.setBattleProgress(turn, activeMode());
        ui_.showArmies(a, b);
    }
    ui_.showResult(engine.winner());
    return {true, turn, mode};
}
