#include "Menu.h"
#include <algorithm>
#include <array>
#include <filesystem>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <limits>
#include <memory>
#include <random>
#include "ArmyBuilder.h"
#include "ArmyGenerator.h"
#include "ArmyFactory.h"
#include "MilitaryAcademy.h"
#include "BattleReplay.h"
#include "BattleRunner.h"
#include "BattleTurnHistory.h"
#include "EventFormatter.h"
#include "SaveSlots.h"
#include "UnitPresentation.h"

namespace {

constexpr std::size_t savesPerPage = 6;

std::string foldAscii(std::string value) {
    for (auto& character : value)
        if (character >= 'A' && character <= 'Z')
            character += 'a' - 'A';
    return value;
}

std::string saveLabel(const SaveSummary& summary) {
    const std::string name = summary.name == SaveSlots::AutosaveName
                                 ? "Автосохранение"
                                 : std::filesystem::path(summary.name).u8string();
    if (!summary.valid)
        return name + "\nСохранение повреждено: " + summary.error;
    const std::string phase = summary.phase == SavePhase::Recruitment ? "Набор армии"
                              : summary.phase == SavePhase::Battle    ? "Бой"
                                                                      : "Бой завершён";
    std::tm date{};
#ifdef _WIN32
    const bool hasDate = localtime_s(&date, &summary.modified) == 0;
#else
    const bool hasDate = localtime_r(&summary.modified, &date) != nullptr;
#endif
    std::ostringstream text;
    text << name << '\n'
         << phase << ", ход " << summary.turn << " | бюджет " << summary.costLimit << " | seed "
         << summary.seed << " | ";
    if (hasDate)
        text << std::put_time(&date, "%d.%m.%Y %H:%M");
    else
        text << "дата неизвестна";
    return text.str();
}

using Builders = std::array<std::optional<ArmyBuilder>, 2>;

RecruitmentSnapshot recruitmentFrame(const Builders& builders, const MilitaryAcademy& academy, int team,
                                     bool privateInput) {
    RecruitmentSnapshot frame;
    const ArmyBuilder& active = *builders[team];
    frame.activeTeam = team;
    frame.limit = active.limit();
    frame.spent = active.spent();
    frame.remaining = active.remaining();
    for (int index = 0; index < 2; ++index) {
        auto& army = frame.armies[index];
        army.name = EventFormatter::teamName(index);
        army.formation = builders[index]->formation();
        if (privateInput && index != team)
            continue;
        army.totalCost = builders[index]->spent();
        for (const auto& record : builders[index]->units()) {
            army.units.push_back(
                {record.spec.kind, record.name, unitui::startingHp(record.spec.kind, record.spec.maxHp),
                 record.spec.maxHp, record.spec.cost,
                 record.spec.melee, record.spec.defense,
                 record.spec.kind == UnitKind::Archer ? record.spec.ranged : 0});
        }
    }
    for (const auto& entry : academy.available()) {
        const Unit& sample = *entry.sample;
        const auto& spec = entry.spec;
        frame.offers.push_back({sample.kind(), sample.cost(), sample.maxHp(), sample.meleeAttack(),
                                spec.ranged, spec.range, sample.defense(), active.canBuy(spec.kind)});
    }
    return frame;
}

BuildResult recruitFromAcademy(ArmyBuilder& draft, const MilitaryAcademy& academy, UnitKind kind,
                               std::mt19937& rng) {
    if (!academy.offers(kind))
        return BuildResult::UnknownKind;
    if (!draft.canBuy(kind))
        return BuildResult::NotEnoughBudget;
    Army recruited;
    if (!academy.tryEnlist(recruited, kind, ArmyGenerator::randomName(rng), draft.remaining())) {
        return BuildResult::NotEnoughBudget;
    }
    auto records = draft.units();
    auto added = SaveService::snapshot(recruited);
    records.push_back(std::move(added.front()));
    // Keep the existing serializable draft and all saved unit characteristics.
    return draft.replaceRoster(std::move(records));
}

const char* buildError(BuildResult result) {
    switch (result) {
    case BuildResult::Ok:
        return "";
    case BuildResult::NotEnoughBudget:
        return "Недостаточно бюджета для этого бойца.";
    case BuildResult::UnknownKind:
        return "В каталоге нет этого типа бойца.";
    case BuildResult::BadPosition:
        return "Такой позиции в строю нет.";
    }
    return "Не удалось изменить состав.";
}

void clearSession(BattleSession& session) {
    // Движок уничтожаем первым: он хранит ссылки на армии.
    session.engine.reset();
    session.armyA.reset();
    session.armyB.reset();
    session.turn = 0;
}

enum class State { Welcome, Setup, Recruitment, Ready, Load, Battle, Result, Exit };

struct Party {
    Builders builders;
    SaveData data;
    BattleTurnHistory battleHistory;
    std::mt19937 armyRng, logRng;
    BattleMode mode = BattleMode::Automatic;
    bool privateInput = false;
    bool resultShown = false;
    State state = State::Welcome;
    State loadReturn = State::Welcome;
    bool resultSaved = false;
    Formation setupFormation = Formation::Column;
    int setupStep = 0, recruitTeam = 0, handoffReturn = -1;
    std::uint32_t setupBudget = 120, setupSeed = 42;
    bool needHandoff = true, draftInitialized = false;
    RecruitmentScreen recruitScreen = RecruitmentScreen::Methods;
    ArmyAlgorithm generatedAlgorithm = ArmyAlgorithm::Random;
    std::size_t archivePage = 0;
    bool deleting = false;
};

// Keep live engine references out of history. SaveData identifies a completed
// turn; the engine is rebuilt only when a transition back to a battle is used.
class PartyNavigation : public Party {
public:
    template <class Action> void execute(Action action) {
        Party before = *this;
        commands.reserve(cursor + 1);
        action();
        commands.resize(cursor);
        commands.push_back(std::move(before));
        ++cursor;
    }

    bool canUndo() const { return cursor != 0; }
    bool canRedo() const { return cursor < commands.size(); }
    void discardRedo() { commands.resize(cursor); }

    template <class Action> void loadSelectedParty(Action action) {
        // Opening the archive, paging and confirming a file form one load.
        // The opening command already owns the original party for undo.
        auto opening = cursor;
        while (opening && commands[opening - 1].state == State::Load) --opening;
        if (opening && commands[opening - 1].state == loadReturn) {
            action();
            cursor = opening;
            discardRedo();
        } else {
            execute(action);
        }
    }

    void undo(BattleSession& live) { restore(false, live); }
    void redo(BattleSession& live) { restore(true, live); }
private:
    void restore(bool forward, BattleSession& live) {
        if (forward ? !canRedo() : !canUndo()) return;
        auto& dest = commands[forward ? cursor : cursor - 1];
        BattleSession restored;
        if (dest.state == State::Ready || dest.state == State::Battle || dest.state == State::Result ||
            (dest.state == State::Load && dest.loadReturn == State::Result))
            restored = BattleReplay::replay(dest.data);
        clearSession(live);
        live = std::move(restored);
        std::swap(static_cast<Party&>(*this), dest);
        if (forward) ++cursor;
        else --cursor;
        resultShown = false;
        if (privateInput && state == State::Recruitment) needHandoff = true;
    }
    std::vector<Party> commands;
    std::size_t cursor = 0;
};

class MenuController : private PartyNavigation {
public:
    MenuController(UserInterface& ui, const UnitCatalog& catalog, const std::string& autosavePath)
        : ui_(ui), catalog_(catalog), autosavePath_(autosavePath) {}
    void run(const std::vector<std::string>& initialMessages);
private:
    UserInterface& ui_;
    const UnitCatalog& catalog_;
    const std::string& autosavePath_;
};

void MenuController::run(const std::vector<std::string>& initialMessages) {
    if (catalog_.specs().empty())
        throw DataError("В каталоге нет типов юнитов");
    const auto cheapest =
        std::min_element(catalog_.specs().begin(), catalog_.specs().end(),
                         [](const UnitSpec& a, const UnitSpec& b) { return a.cost < b.cost; });
    const auto minBudget = static_cast<std::uint32_t>(cheapest->cost);
    MilitaryAcademy academy(catalog_);
    BattleSession session;
    bool restoreJournal = false;
    std::vector<std::string> pendingMessages = initialMessages;
    auto showPendingMessages = [&] {
        for (const auto& text : pendingMessages)
            ui_.message(text);
        pendingMessages.clear();
    };
    const auto parent = std::filesystem::path(autosavePath_).parent_path();
    const std::string saveDir = parent.empty() ? "." : parent.string();

    SaveFileHistory archiveHistory;
    auto store = [&](const std::string& path, SavePhase phase, int turn) {
        SaveData snapshot = data;
        snapshot.phase = phase;
        snapshot.turn = turn;
        SaveService::saveToFile(snapshot, path);
    };
    auto checkpoint = [&](SavePhase phase, int turn) {
        data.phase = phase;
        data.turn = turn;
        try {
            store(autosavePath_, phase, turn);
        } catch (const DataError& error) {
            ui_.message(std::string("Не удалось выполнить автосохранение: ") + error.what());
        } catch (const std::filesystem::filesystem_error& error) {
            ui_.message(std::string("Не удалось создать папку автосохранения: ") + error.what());
        }
    };
    auto saveByName = [&](SavePhase phase, int turn) {
        while (true) {
            try {
                const auto suggestion = SaveSlots::suggestName(saveDir);
                const auto typed = ui_.readText("Имя сохранения [" + suggestion + "]: ", 64);
                if (!typed)
                    return;
                const auto name = typed->empty() ? suggestion : *typed;
                // SaveSlots проверяет имя; путь из UTF-8 сохраняет кириллицу на Windows.
                SaveSlots::pathFor(saveDir, name);
                const auto path = parent / std::filesystem::u8path(name + ".txt");
                if (foldAscii(name) == SaveSlots::AutosaveName ||
                    foldAscii(path.filename().u8string()) ==
                        foldAscii(std::filesystem::path(autosavePath_).filename().u8string())) {
                    throw DataError("Это имя зарезервировано для автосохранения");
                }
                if (std::filesystem::exists(path)) {
                    std::error_code error;
                    if (std::filesystem::equivalent(path, autosavePath_, error)) {
                        throw DataError("Этот файл используется для автосохранения");
                    }
                    ui_.message("Сохранение «" + name + "» уже существует.");
                    const auto choice = ui_.choose({{1, "Перезаписать"}, {0, "Отмена", true, true}});
                    if (!choice || *choice == 0)
                        return;
                }
                auto snapshot = data;
                snapshot.phase = phase;
                snapshot.turn = turn;
                archiveHistory.save(path.string(), snapshot);
                discardRedo();
                ui_.message("Сохранено: " + name + " (ход " + std::to_string(turn) + ").");
                return;
            } catch (const DataError& error) {
                ui_.message(std::string("Не удалось сохранить игру: ") + error.what());
            } catch (const std::filesystem::filesystem_error& error) {
                ui_.message(std::string("Не удалось сохранить игру: ") + error.what());
                return;
            }
        }
    };
    auto selectSave = [&]() -> std::optional<std::string> {
        auto& page = archivePage;
        while (true) {
            ui_.setSessionHistory(canUndo(), canRedo());
            // Refresh after deletion and keep the last page within the new list.
            const auto saves = SaveSlots::list(saveDir);
            if (saves.empty() && !archiveHistory.canUndo() && !archiveHistory.canRedo()) {
                pendingMessages.push_back("Сохранений нет.");
                return std::nullopt;
            }
            page = saves.empty() ? 0 : std::min(page, (saves.size() - 1) / savesPerPage);
            const auto nextPage = static_cast<std::uint32_t>(saves.size() + 1);
            const auto previousPage = nextPage + 1;
            const auto toggleDelete = nextPage + 2;
            if (saves.empty()) ui_.message("Сохранений нет.");
            else ui_.message(std::string(deleting ? "Выберите сохранение для удаления — " : "Сохранения — ") +
                        "страница " + std::to_string(page + 1) + " из " +
                        std::to_string((saves.size() + savesPerPage - 1) / savesPerPage) + ".");
            std::vector<MenuChoice> choices;
            const auto end = std::min(saves.size(), (page + 1) * savesPerPage);
            for (std::size_t index = page * savesPerPage; index < end; ++index) {
                const auto label = saveLabel(saves[index]);
                choices.push_back(
                    {static_cast<std::uint32_t>(index + 1), label, deleting || saves[index].valid});
                if (!saves[index].valid)
                    ui_.message(label);
            }
            choices.push_back({previousPage, "Предыдущая страница", page > 0});
            choices.push_back({nextPage, "Следующая страница", end < saves.size()});
            choices.push_back({toggleDelete, deleting ? "К списку сохранений" : "Удаление сохранений"});
            choices.push_back({0, "Назад", true, true});
            const auto undoArchive = toggleDelete + 1, redoArchive = undoArchive + 1;
            if (archiveHistory.canUndo()) choices.push_back({undoArchive, "Отменить изменение архива"});
            if (archiveHistory.canRedo()) choices.push_back({redoArchive, "Повторить изменение архива"});
            const auto action = ui_.choose(choices);
            if (action && (*action == undoArchive || *action == redoArchive)) {
                if (*action == undoArchive) archiveHistory.undo();
                else archiveHistory.redo();
                continue;
            }
            if (!action || *action == 0)
                return std::nullopt;
            if (*action == toggleDelete) {
                execute([&] { deleting = !deleting; });
                continue;
            }
            if (*action == nextPage) {
                if (end < saves.size())
                    execute([&] { ++page; });
            } else if (*action == previousPage) {
                if (page > 0)
                    execute([&] { --page; });
            } else if (*action <= saves.size() && *action > page * savesPerPage && *action <= end) {
                const auto& selected = saves[*action - 1];
                if (!deleting) {
                    if (selected.valid)
                        return selected.path;
                    continue;
                }
                ui_.message("Удалить сохранение «" + selected.name + "»?");
                if (selected.name == SaveSlots::AutosaveName) {
                    ui_.message("Автосохранение появится снова при следующем сохранении прогресса.");
                }
                const auto confirm = ui_.choose({{1, "Удалить сохранение"}, {0, "Отмена", true, true}});
                if (!confirm || *confirm == 0)
                    continue;
                const std::filesystem::path file(selected.path);
                // Delete only a .txt file enumerated directly in the saves directory.
                if (file.extension() != ".txt" || !std::filesystem::equivalent(file.parent_path(), saveDir)) {
                    throw DataError("Файл находится вне папки сохранений");
                }
                const bool removed = archiveHistory.erase(file.string());
                if (removed) discardRedo();
                ui_.message(removed ? "Сохранение удалено."
                                      : "Сохранение уже отсутствует.");
            }
        }
    };
    auto saveRecruitment = [&] {
        discardRedo();
        data.setStartingFormation(setupFormation);
        data.armyA = builders[0]->units();
        data.armyB = builders[1]->units();
        checkpoint(SavePhase::Recruitment, 0);
    };
    auto selectMode = [&] {
        ui_.message("Управление ходами: автобой запускает ходы автоматически; "
                    "«По одному ходу» — после вашей команды.");
        const auto choice = ui_.choose({{1, "Автобой"},
                                        {2, "По одному ходу"},
                                        {uiAction::Back, "Назад", true, true},
                                        {0, "В главное меню"}});
        return choice;
    };
    auto selectInput = [&] {
        ui_.message("Видимость армий при наборе: открытый набор — составы видны обоим игрокам; "
                    "скрытый — игроки набирают армии по очереди и не видят состав соперника.");
        const auto choice = ui_.choose({{1, "Открытый набор"},
                                        {2, "Скрытый набор"},
                                        {uiAction::Back, "Назад", true, true},
                                        {0, "В главное меню"}});
        return choice;
    };
    auto selectFormation = [&] {
        ui_.message("Выберите общий строй для обеих армий.");
        std::vector<MenuChoice> choices;
        for (const auto& option : formationui::Options)
            choices.push_back({option.action, option.name});
        choices.push_back({uiAction::Back, "Назад", true, true});
        choices.push_back({0, "В главное меню"});
        return ui_.choose(choices);
    };
    auto generateDraft = [&] {
        const auto factory = makeArmyFactory(generatedAlgorithm, catalog_);
        Army generated = factory->createArmy(data.costLimit, armyRng);
        builders[recruitTeam]->replaceRoster(SaveService::snapshot(generated));
        saveRecruitment();
    };
    auto enterReady = [&] {
        clearSession(session);
        battleHistory = {};
        session.armyA = std::make_unique<Army>(builders[0]->build());
        session.armyB = std::make_unique<Army>(builders[1]->build());
        session.engine = std::make_unique<BattleEngine>(*session.armyA, *session.armyB, data.seed);
        data.setStartingFormation(setupFormation);
        data.armyA = builders[0]->units();
        data.armyB = builders[1]->units();
        checkpoint(SavePhase::Battle, 0);
        state = State::Ready;
    };
    auto undoBattleTurn = [&] {
        if (!battleHistory.undoTurn(session, data, logRng)) return;
        battleHistory.reviewing = true;
        ui_.rewindBattle(session.turn);
        checkpoint(SavePhase::Battle, session.turn);
        resultShown = resultSaved = false;
        state = State::Battle;
    };
    auto startNewSetup = [&] {
        clearSession(session);
        static_cast<Party&>(*this) = Party{};
        state = State::Setup;
    };
    auto openArchive = [&] {
        loadReturn = state;
        archivePage = 0;
        deleting = false;
        state = State::Load;
    };

    auto finishSetup = [&] {
        const bool changedSeed = !draftInitialized || data.seed != setupSeed;
        const bool changedBudget = !draftInitialized || data.costLimit != static_cast<int>(setupBudget);
        clearSession(session);
        if (changedSeed) {
            armyRng.seed(setupSeed);
            logRng.seed(setupSeed);
        }
        if (changedBudget || setupFormation != data.formations[0] || setupFormation != data.formations[1]) {
            for (auto& builder : builders) {
                const auto records = builder && builder->spent() <= static_cast<int>(setupBudget)
                                         ? builder->units()
                                         : std::vector<UnitRecord>{};
                builder = ArmyBuilder::restore(catalog_, static_cast<int>(setupBudget), records,
                                         setupFormation);
            }
        }
        data.costLimit = static_cast<int>(setupBudget);
        data.seed = setupSeed;
        draftInitialized = true;
        resultShown = false;
        resultSaved = false;
        recruitTeam = 0;
        recruitScreen = RecruitmentScreen::Methods;
        needHandoff = true;
        handoffReturn = -1;
        saveRecruitment();
        state = State::Recruitment;
    };

    while (state != State::Exit) {
      ui_.setSessionHistory(canUndo(), canRedo());
      try {
        switch (state) {
        case State::Welcome: {
            ui_.clearDisplay();
            ui_.setStage(ViewStage::MainMenu);
            ui_.message("Shieldwall — новая партия или загрузка сохранения.");
            showPendingMessages();
            const auto choice = ui_.choose({{1, "Новая партия"}, {2, "Загрузить"}, {0, "Выход"}});
            if (!choice || *choice == 0)
                return;
            execute([&] {
                if (*choice == 1) startNewSetup();
                else openArchive();
            });
            break;
        }
        case State::Setup: {
            ui_.setStage(ViewStage::Setup);
            try {
                if (setupStep < 2) {
                    const auto value = setupStep == 0
                        ? ui_.readSetupNumber("Бюджет каждой армии: ", minBudget, std::numeric_limits<int>::max(),
                                              NumberCancel::Previous, setupBudget)
                        : ui_.readSetupNumber("Seed для случайной генерации (например, 42): ", 0,
                                              std::numeric_limits<std::uint32_t>::max(), NumberCancel::Previous, setupSeed);
                    execute([&] {
                        if (!value) state = State::Welcome;
                        else {
                            (setupStep == 0 ? setupBudget : setupSeed) = *value;
                            ++setupStep;
                        }
                    });
                } else {
                    const auto choice = setupStep == 2 ? selectMode() : setupStep == 3 ? selectInput() : selectFormation();
                    execute([&] {
                        if (!choice || *choice == 0) state = State::Welcome;
                        else if (*choice == uiAction::Back) --setupStep;
                        else if (setupStep == 2) {
                            mode = *choice == 2 ? BattleMode::Manual : BattleMode::Automatic;
                            ++setupStep;
                        } else if (setupStep == 3) {
                            privateInput = *choice == 2;
                            ++setupStep;
                        } else {
                            for (const auto& option : formationui::Options)
                                if (option.action == *choice) setupFormation = option.kind;
                            finishSetup();
                        }
                    });
                }
            } catch (const ViewBack&) {
                execute([&] {
                    if (setupStep == 0) state = State::Welcome;
                    else --setupStep;
                });
            }
            break;
        }
        case State::Recruitment: {
            ui_.setStage(ViewStage::Recruitment);
            const int team = recruitTeam;
            if (needHandoff && privateInput) {
                try {
                    if (!ui_.handoff(team))
                        return;
                } catch (const ViewBack&) {
                    execute([&] {
                        needHandoff = false;
                        if (handoffReturn < 0) {
                            setupStep = 4;
                            state = State::Setup;
                        } else if (handoffReturn == 2)
                            enterReady();
                        else {
                            recruitTeam = handoffReturn;
                            recruitScreen = RecruitmentScreen::Methods;
                        }
                    });
                    break;
                }
            }
            needHandoff = false;
            auto frame = recruitmentFrame(builders, academy, team, privateInput);
            frame.screen = recruitScreen;
            ui_.showRecruitment(frame);
            const bool hasUnits = !builders[team]->units().empty();
            std::vector<MenuChoice> choices;
            if (recruitScreen == RecruitmentScreen::Methods) {
                ui_.message(std::string("Набор армии: ") + EventFormatter::teamName(team));
                choices = {{1, "Случайный набор"}, {2, "Ручной набор"}, {3, "Набор по цене"}};
            } else {
                for (const auto& offer : frame.offers)
                    choices.push_back({unitui::buyAction(offer.kind),
                                       std::string("Купить: ") + unitKindName(offer.kind), offer.enabled});
            }
            // Console actions; SFML exposes these edits directly on the cards.
            choices.push_back({20, "Удалить бойца", hasUnits});
            choices.push_back({21, "Переместить бойца", builders[team]->units().size() > 1});
            choices.push_back({uiAction::ClearArmy, "Очистить армию", hasUnits});
            choices.push_back({30, "Армия готова", hasUnits});
            choices.push_back({uiAction::Back, "Назад", true, true});
            choices.push_back({0, "В главное меню"});
            choices.push_back({22, "Отменить изменение", builders[team]->canUndo()});
            choices.push_back({23, "Повторить изменение", builders[team]->canRedo()});
            const auto choice = ui_.choose(choices);
            if (!choice)
                return;
            if (*choice == 0) {
                execute([&] { state = State::Welcome; });
                break;
            }
            if (*choice == uiAction::Back) {
                execute([&] {
                    if (recruitScreen != RecruitmentScreen::Methods)
                        recruitScreen = RecruitmentScreen::Methods;
                    else if (team == 1) {
                        recruitTeam = 0;
                        needHandoff = true;
                        handoffReturn = 1;
                    } else {
                        setupStep = 4;
                        state = State::Setup;
                    }
                });
                break;
            }
            if (*choice == 22 || *choice == 23) {
                if (*choice == 22) builders[team]->undo();
                else builders[team]->redo();
                saveRecruitment();
                break;
            }
            if (*choice == uiAction::ClearArmy) {
                builders[team]->replaceRoster({});
                saveRecruitment();
                break;
            }
            if (*choice == 30) {
                if (!hasUnits) {
                    ui_.message("В армии должен быть хотя бы один боец. Выберите автоматический или ручной набор.");
                    break;
                }
                execute([&] {
                    if (team == 1) enterReady();
                    else {
                        recruitTeam = 1;
                        recruitScreen = RecruitmentScreen::Methods;
                        needHandoff = true;
                        handoffReturn = 0;
                    }
                });
                break;
            }
            if (recruitScreen == RecruitmentScreen::Methods &&
                (*choice == 1 || *choice == 2 || *choice == 3)) {
                if (*choice == 2)
                    execute([&] { recruitScreen = RecruitmentScreen::Academy; });
                else if (*choice == 1 || *choice == 3) {
                    generatedAlgorithm = *choice == 3 ? ArmyAlgorithm::Compact : ArmyAlgorithm::Random;
                    generateDraft();
                }
                break;
            }
            BuildResult outcome = BuildResult::UnknownKind;
            if (*choice == uiAction::ArmyEdit) {
                if (const auto edit = ui_.takeArmyEdit())
                    outcome = edit->kind == ArmyEdit::Kind::Remove
                                  ? builders[team]->remove(edit->from)
                                  : builders[team]->move(edit->from, edit->to);
            } else {
                const auto purchase =
                    std::find_if(frame.offers.begin(), frame.offers.end(),
                                 [&](const RecruitmentOffer& o) { return unitui::buyAction(o.kind) == *choice; });
                if (purchase != frame.offers.end())
                    outcome = recruitFromAcademy(*builders[team], academy, purchase->kind, armyRng);
                else if (*choice == 20 || *choice == 21) {
                    const auto size = static_cast<std::uint32_t>(builders[team]->units().size());
                    if (size == 0)
                        break;
                    const auto from =
                        ui_.readNumberCancelable("Номер бойца в составе армии: ", 1, size, NumberCancel::Dialog);
                    if (!from)
                        break;
                    if (*choice == 20)
                        outcome = builders[team]->remove(*from - 1);
                    else {
                        const auto to =
                            ui_.readNumberCancelable("Новый номер бойца в составе армии: ", 1, size, NumberCancel::Dialog);
                        if (!to)
                            break;
                        outcome = builders[team]->move(*from - 1, *to - 1);
                    }
                }
            }
            if (outcome == BuildResult::Ok)
                saveRecruitment();
            else
                ui_.message(buildError(outcome));
            break;
        }
        case State::Ready: {
            ui_.setStage(ViewStage::Recruitment);
            ui_.message("Бюджет каждой армии: " + std::to_string(data.costLimit) + ", seed: " + std::to_string(data.seed) +
                        ". Обе армии готовы.");
            ui_.showArmies(*session.armyA, *session.armyB);
            showPendingMessages();
            const auto choice =
                ui_.choose({{1, "К бою"}, {uiAction::Back, "Назад", true, true}, {0, "В главное меню"}});
            if (!choice)
                return;
            if (*choice == 0) {
                execute([&] { state = State::Welcome; });
                break;
            }
            if (*choice == uiAction::Back) {
                execute([&] {
                    clearSession(session);
                    saveRecruitment();
                    recruitTeam = 1;
                    recruitScreen = RecruitmentScreen::Methods;
                    needHandoff = true;
                    handoffReturn = 2;
                    state = State::Recruitment;
                });
            } else if (*choice == 1)
                execute([&] { state = State::Battle; });
            break;
        }
        case State::Load: {
            try {
                const auto path = selectSave();
                if (!path) {
                    execute([&] { state = loadReturn; });
                    break;
                }
                if (loadReturn == State::Ready || loadReturn == State::Result) {
                    const auto confirm =
                        ui_.choose({{1, "Заменить текущую партию"}, {0, "Отмена", true, true}});
                    if (!confirm || *confirm == 0) {
                        execute([&] { state = loadReturn; });
                        break;
                    }
                }
                SaveData loaded = SaveService::loadFromFile(*path);
                Builders drafts;
                BattleSession restored;
                auto loadedMode = mode;
                if (loaded.phase == SavePhase::Recruitment) {
                    drafts[0] = ArmyBuilder::restore(catalog_, loaded.costLimit, loaded.armyA, loaded.formations[0]);
                    drafts[1] = ArmyBuilder::restore(catalog_, loaded.costLimit, loaded.armyB, loaded.formations[0]);
                } else {
                    if (loaded.armyA.empty() || loaded.armyB.empty())
                        throw DataError("сохранение боя должно содержать две стартовые армии");
                    restored = BattleReplay::replay(loaded);
                    if (loaded.phase == SavePhase::Result && !restored.engine->finished())
                        throw DataError("сохранение результата содержит незавершённый бой");
                    if (!restored.engine->finished()) {
                        ui_.clearDisplay();
                        resultShown = false;
                        ui_.setStage(ViewStage::Setup);
                        const auto choice = selectMode();
                        if (choice && *choice == uiAction::Back) break;
                        if (!choice || *choice == 0) {
                            execute([&] { state = State::Welcome; });
                            break;
                        }
                        loadedMode = *choice == 2 ? BattleMode::Manual : BattleMode::Automatic;
                    }
                }
                loadSelectedParty([&] {
                    clearSession(session);
                    static_cast<Party&>(*this) = Party{};
                    data = std::move(loaded);
                    armyRng.seed(data.seed);
                    logRng.seed(data.seed);
                    mode = loadedMode;
                    if (data.phase == SavePhase::Recruitment) {
                        builders = std::move(drafts);
                        draftInitialized = true;
                        setupBudget = static_cast<std::uint32_t>(data.costLimit);
                        setupSeed = data.seed;
                        setupFormation = data.formations[0];
                        setupStep = 2;
                        state = State::Setup;
                    } else {
                        session = std::move(restored);
                        if (!session.engine->finished() && session.armyA->formation() != session.armyB->formation()) {
                            SharedFormationCommand normalize(session, data, session.armyA->formation());
                            normalize.execute(session, data);
                            checkpoint(SavePhase::Battle, session.turn);
                        }
                        state = session.engine->finished() ? State::Result : State::Battle;
                    }
                });
                ui_.clearDisplay();
                ui_.message("Сохранение загружено. Завершено ходов: " + std::to_string(data.turn) + ".");
            } catch (const DataError& error) {
                pendingMessages.push_back(std::string("Не удалось загрузить сохранение: ") + error.what());
                state = loadReturn;
            } catch (const std::filesystem::filesystem_error& error) {
                pendingMessages.push_back(std::string("Не удалось загрузить сохранение: ") + error.what());
                state = loadReturn;
            }
            break;
        }
        case State::Battle: {
            ui_.setStage(ViewStage::Battle);
            if (restoreJournal) {
                battleHistory.restoreJournal(ui_);
                restoreJournal = false;
            }
            const auto outcome = BattleRunner(ui_).run(
                *session.engine, *session.armyA, *session.armyB, logRng, mode, session.turn,
                [&](int turn) { discardRedo(); checkpoint(SavePhase::Battle, turn); },
                [&](int turn) { saveByName(SavePhase::Battle, turn); }, &battleHistory, &session, &data);
            session.turn = outcome.turn;
            mode = outcome.mode;
            if (outcome.action == TurnAction::UndoSession || outcome.action == TurnAction::RedoSession)
                throw ViewSessionHistory{outcome.action == TurnAction::RedoSession};
            if (outcome.action == TurnAction::Undo) {
                undoBattleTurn();
                break;
            }
            resultShown = outcome.finished;
            if (outcome.finished) state = State::Result;
            else execute([&] { state = State::Welcome; });
            break;
        }
        case State::Result: {
            if (!resultSaved) {
                checkpoint(SavePhase::Result, session.turn);
                resultSaved = true;
            }
            ui_.setStage(ViewStage::Result);
            if (restoreJournal) {
                battleHistory.restoreJournal(ui_);
                restoreJournal = false;
            }
            ui_.setBattleProgress(session.turn, mode);
            if (!resultShown) {
                ui_.showArmies(*session.armyA, *session.armyB);
                ui_.showResult(session.engine->winner());
                resultShown = true;
            }
            showPendingMessages();
            std::vector<MenuChoice> choices{{1, "Новая партия"}, {2, "Загрузить"}, {0, "В главное меню", true, true}};
            if (std::get_if<BattleTurnCommand>(battleHistory.previous()))
                choices.push_back({uiAction::UndoTurn, "Отменить ход"});
            const auto choice = ui_.choose(choices);
            if (!choice)
                return;
            if (*choice == uiAction::UndoTurn) {
                undoBattleTurn();
                break;
            }
            execute([&] {
                if (*choice == 0) state = State::Welcome;
                else if (*choice == 1) startNewSetup();
                else openArchive();
            });
            break;
        }
        case State::Exit:
            return;
        }
      } catch (const ViewSessionHistory& request) {
          if (request.redo) redo(session);
          else undo(session);
          pendingMessages.clear();
          ui_.clearDisplay();
          restoreJournal = state == State::Battle || state == State::Result ||
                           (state == State::Load && loadReturn == State::Result);
          if (state == State::Recruitment || state == State::Ready ||
              state == State::Battle || state == State::Result)
              checkpoint(data.phase, data.turn);
      }
    }
}
} // namespace

void Menu::run(const std::vector<std::string>& initialMessages) {
    MenuController(ui_, catalog_, autosavePath_).run(initialMessages);
}
