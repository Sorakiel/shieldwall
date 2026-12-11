#pragma once
#include <memory>
#include <variant>
#include <vector>
#include "BattleReplay.h"
#include "UserInterface.h"

// The engine's save format already defines an exact, portable reconstruction
// of a turn. Keep the separate text RNG too, so redo repeats the same phrases.
struct BattleTurnCommand {
    int previousTurn;
    std::shared_ptr<const std::mt19937> phrases;
    std::shared_ptr<const std::vector<BattleJournalEntry>> journal;

    std::vector<BattleEvent> execute(BattleEngine& engine) const { return engine.nextTurn(); }
    void undo(BattleSession& session, const SaveData& initial, std::mt19937& rng) const {
        // Use the exact engine snapshot when the turn was played in this session.
        // Replay is a fallback after loading or restoring a navigation checkpoint.
        if (session.engine && session.engine->currentTurn() == previousTurn + 1 &&
            session.engine->undoTurn()) {
            session.turn = previousTurn;
            rng = *phrases;
            return;
        }
        auto checkpoint = initial;
        checkpoint.phase = SavePhase::Battle;
        checkpoint.turn = previousTurn;
        auto restored = BattleReplay::replay(checkpoint);
        session = std::move(restored);
        rng = *phrases;
    }
    std::vector<BattleEvent> redo(BattleEngine& engine, std::mt19937& rng) const {
        rng = *phrases;
        if (engine.currentTurn() == previousTurn && engine.canRedo()) return engine.redoTurn();
        return execute(engine);
    }
};

struct BattleModeCommand {
    BattleMode before, after;
    void execute(BattleMode& mode) const { mode = after; }
    void undo(BattleMode& mode) const { mode = before; }
    void redo(BattleMode& mode) const { execute(mode); }
};

class BattleTurnHistory {
public:
    using Command = std::variant<BattleTurnCommand, BattleModeCommand, SharedFormationCommand>;

    const Command* previous() const { return cursor_ ? &commands_[cursor_ - 1] : nullptr; }
    const Command* next() const { return cursor_ < commands_.size() ? &commands_[cursor_] : nullptr; }
    void record(Command command) {
        commands_.erase(commands_.begin() + cursor_, commands_.end());
        commands_.push_back(std::move(command));
        ++cursor_;
    }
    void didUndo() { --cursor_; }
    void didRedo() { ++cursor_; }
    void replaceRedo(BattleTurnCommand command) {
        commands_[cursor_] = std::move(command);
        didRedo();
    }
    void restoreJournal(UserInterface& ui) const {
        for (std::size_t i = 0; i < cursor_; ++i) {
            const auto* turn = std::get_if<BattleTurnCommand>(&commands_[i]);
            if (turn && turn->journal)
                for (const auto& entry : *turn->journal) ui.restoreJournalEntry(entry);
        }
    }
    bool undoTurn(BattleSession& session, const SaveData& initial, std::mt19937& rng) {
        const auto* command = std::get_if<BattleTurnCommand>(previous());
        if (!command) return false;
        command->undo(session, initial, rng);
        didUndo();
        return true;
    }

    // Reviewing a past position stops the automatic timer, even if the
    // underlying mode is automatic. Explicitly choosing a mode resumes play.
    bool reviewing = false;

private:
    std::vector<Command> commands_;
    std::size_t cursor_ = 0;
};
