#include "Mage.h"
#include <iostream>
#include <algorithm>
#include <deque>
#include <limits>
#include <set>
#include <sstream>
#include <string>
#include "ArmyGenerator.h"
#include "BattleRunner.h"
#include "EventFormatter.h"
#include "Menu.h"
#include "ConsoleUI.h"
#include "BattlePlayback.h"
#include "GulyayGorodAdapter.h"

namespace {

    int failures = 0;

    void check(bool ok, const char* expression, int line) {
        if (!ok) {
            ++failures;
            std::cerr << "FAIL (line " << line << "): " << expression << '\n';
        }
    }

#define CHECK(expression) check((expression), #expression, __LINE__)

    bool contains(const std::string& text, const std::string& part) {
        return text.find(part) != std::string::npos;
    }

    void testFormatter() {
        const std::vector<BattleEvent> events = {
            {EventType::Melee, 12, 0, "Тиль", "Гурм", 37, -13},
            {EventType::Shot, 12, 1, "Вейн", "Тиль", 23, 19},
            {EventType::Miss, 12, 0, "Тиль"},
            {EventType::OutOfRange, 12, 1, "Вейн"},
            {EventType::Death, 12, 0, "Тиль"},
            {EventType::Promote, 12, 1, "Вейн"},
            {EventType::BattleEnd, 12, 1}
        };
        std::mt19937 rng(42);
        const std::string melee = EventFormatter::format(events[0], rng);
        CHECK(contains(melee, "урон: 37, здоровье цели: -13"));
        CHECK(contains(melee, "«Тиль»") && contains(melee, "«Гурм»"));
        const std::string shot = EventFormatter::format(events[1], rng);
        CHECK(contains(shot, "урон: 23, здоровье цели: 19"));
        CHECK(contains(shot, "«Вейн»") && contains(shot, "«Тиль»"));

        for (const BattleEvent& event : events) {
            std::set<std::string> phrases;
            for (std::uint32_t seed = 0; seed < 32; ++seed) {
                std::mt19937 phraseRng(seed);
                const std::string text = EventFormatter::format(event, phraseRng);
                CHECK(contains(text, "[Ход 12]"));
                CHECK(contains(text, event.team == 0 ? "[Синие]" : "[Красные]"));
                if (event.type == EventType::OutOfRange) CHECK(contains(text, "дальности"));
                if (event.type == EventType::Promote) CHECK(contains(text, "перв"));
                if (event.type == EventType::BattleEnd) CHECK(contains(text, "Побед"));
                phrases.insert(text);
            }
            CHECK(phrases.size() == 2);
        }

        std::istringstream noInput;
        std::ostringstream first, second;
        ConsoleUI firstUi(noInput, first), secondUi(noInput, second);
        std::mt19937 firstRng(4000000000u), secondRng(4000000000u);
        firstUi.showEvents(events, firstRng);
        secondUi.showEvents(events, secondRng);
        CHECK(first.str() == second.str());
        const auto before = first.str();
        firstUi.showEvents({}, firstRng);
        CHECK(first.str() == before);
    }

    void testInput() {
        std::istringstream in("\nwrong\n-1\n12tail\n4.2\n4294967296\n9\n101\n 42 \r\n0\n4294967295\n");
        std::ostringstream out;
        ConsoleUI ui(in, out);
        CHECK(ui.readNumber("> ", 10, 100) == 42u);
        CHECK(ui.readNumber("> ", 0, 1) == 0u);
        CHECK(ui.readNumber("> ", 0, std::numeric_limits<std::uint32_t>::max()) == 4294967295u);
        CHECK(!ui.readNumber("> ", 0, 1));
        CHECK(contains(out.str(), "Введите целое число от 10 до 100"));
        CHECK(contains(out.str(), "Ввод завершён"));
    }

    std::string menuOutput(const std::string& input, const UnitCatalog& catalog) {
        std::istringstream in(input);
        std::ostringstream out;
        ConsoleUI ui(in, out);
        Menu(ui, catalog, "build/ui-menu-tests/autosave.txt").run();
        return out.str();
    }

    void testMenu() {
        const auto catalog = UnitCatalog::loadFromFile("data/units.txt");
        const std::string script = "1\n9\n40\n42\n1\n1\n1\n1\n99\n7\n1\n7\n1\n0\n0\n";
        const std::string first = menuOutput(script, catalog);
        CHECK(first == menuOutput(script, catalog));
        CHECK(contains(first, "Введите целое число от 10"));
        CHECK(contains(first, "Введите целое число от 0 до 10"));
        CHECK(contains(first, "Отменить изменение") && contains(first, "Повторить изменение"));
        CHECK(contains(first, "Ход завершён"));
        CHECK(contains(first, "Итог: победили"));
        CHECK(contains(first, "Новая партия"));

        // Ни отмена, ни конец ввода не должны запускать бой.
        for (const std::string scriptBeforeBattle : {"", "1\n10\n", "1\n10\n42\n1\n1\n", "1\n10\n42\n1\n1\n1\n1\n0\n"}) {
            CHECK(!contains(menuOutput(scriptBeforeBattle, catalog), "Ход завершён"));
        }
        const std::string regenerated = menuOutput("1\n40\n0\n1\n1\n1\n1\n1\n7\n1\n1\n7\n1\n0\n0\n", catalog);
        CHECK(contains(regenerated, "Итог: победили"));
        const std::string reset = menuOutput("1\n40\n42\n1\n1\n1\n1\n7\n1\n7\n1\n1\n10\n0\n1\n1\n1\n1\n7\n1\n7\n1\n0\n0\n",catalog);
        const auto result = reset.find("Итог: победили");
        CHECK(result != std::string::npos);
        CHECK(reset.find("Итог: победили", result + 1) != std::string::npos);
        CHECK(contains(reset, "Бюджет каждой армии: 10, seed: 0"));
    }

    void testRunnerUsesEngineAndLeavesInputAlone() {
        const auto catalog = UnitCatalog::loadFromFile("data/units.txt");
        ArmyGenerator generator(catalog);
        std::mt19937 firstArmyRng(51), secondArmyRng(51), logRng(42);
        Army a = generator.generate(70, firstArmyRng);
        Army b = generator.generate(70, firstArmyRng);
        Army expectedA = generator.generate(70, secondArmyRng);
        Army expectedB = generator.generate(70, secondArmyRng);
        BattleEngine engine(a, b, 42), expectedEngine(expectedA, expectedB, 42);
        std::istringstream input("0\n");
        std::ostringstream output;
        ConsoleUI ui(input, output);
        BattleRunner(ui).run(engine, a, b, logRng);
        expectedEngine.runToEnd();
        CHECK(engine.finished());
        CHECK(engine.winner() == expectedEngine.winner());
        CHECK(input.peek() == '0');
        std::ostringstream expectedOutput, actualOutput;
        ConsoleUI expectedUi(input, expectedOutput), actualUi(input, actualOutput);
        expectedUi.showArmies(expectedA, expectedB);
        actualUi.showArmies(a, b);
        CHECK(expectedOutput.str() == actualOutput.str());
        // The UI must report the engine's outcome regardless of catalog balance.
        std::ostringstream resultOutput;
        ConsoleUI resultUi(input, resultOutput);
        resultUi.showResult(expectedEngine.winner());
        CHECK(contains(output.str(), resultOutput.str()));

        // Повторный запуск завершённого боя не вызывает лишний ход.
        std::ostringstream finishedOutput;
        ConsoleUI finishedUi(input, finishedOutput);
        BattleRunner(finishedUi).run(engine, a, b, logRng);
        CHECK(!contains(finishedOutput.str(), "Ход завершён"));
    }

    class RecordingView final : public View {
    public:
        std::vector<BattleSnapshot> frames;
        std::vector<std::string> messages;
        struct EventText { int turn; int team; std::string text; };
        std::vector<EventText> eventTexts;
        std::vector<BattleEvent> animationEvents;
        std::vector<ViewStage> stages;
        std::deque<std::uint32_t> numbers;
        std::deque<std::uint32_t> actions;
        bool closeAfterFrame = false;

        void setStage(ViewStage stage) override { stages.push_back(stage); }
        std::optional<std::uint32_t> readNumber(const std::string&, std::uint32_t,
            std::uint32_t) override {
            if (numbers.empty()) return std::nullopt;
            const auto number = numbers.front();
            numbers.pop_front();
            return number;
        }
        std::optional<std::uint32_t> choose(const std::vector<MenuChoice>&) override {
            if (actions.empty()) return std::nullopt;
            const auto action = actions.front();
            actions.pop_front();
            return action;
        }
        void message(const std::string& text) override { messages.push_back(text); }
        void battleMessage(int turn, int team, const std::string& text) override {
            eventTexts.push_back({turn, team, text});
            View::battleMessage(turn, team, text);
        }
        void battleEvent(const BattleEvent& event, const std::string& text) override {
            animationEvents.push_back(event);
            View::battleEvent(event, text);
        }
        void showArmies(const BattleSnapshot& frame) override {
            frames.push_back(frame);
            if (closeAfterFrame && frames.size() == 2) throw ViewClosed{};
        }
    };

    void testViewOwnsSnapshotsAndReceivesFormattedEvents() {
        RecordingView view;
        ConsoleUI ui(view);
        Army a, b;
        a.add(std::make_unique<LightUnit>("Тиль", 20, 7, 1, 10));
        b.add(std::make_unique<HeavyUnit>("Гурм", 45, 9, 5, 30));
        ui.showArmies(a, b);
        a.front()->takeDamage(100);
        a.removeDead();
        ui.showArmies(a, b);
        CHECK(view.frames.size() == 2);
        CHECK(view.frames[0].armies[0].units[0].name == "Тиль");
        CHECK(view.frames[0].armies[0].units[0].hp == 20);
        CHECK(view.frames[0].armies[0].units[0].maxHp == 20);
        CHECK(!view.frames[0].finished);
        CHECK(view.frames[1].finished);
        CHECK(view.frames[1].armies[0].units.empty());

        const BattleEvent event{ EventType::Shot, 1, 0, "Вейн", "Гурм", 5, 40 };
        std::mt19937 rng(42), expectedRng(42);
        const auto expected = EventFormatter::format(event, expectedRng);
        ui.showEvents({ event }, rng);
        CHECK(view.messages.back() == expected);
        CHECK(view.animationEvents.size() == 1);
        CHECK(view.animationEvents.back().type == EventType::Shot);
        CHECK(view.animationEvents.back().damage == 5 && view.animationEvents.back().hpLeft == 40);
        CHECK(view.eventTexts.size() == 1);
        CHECK(view.eventTexts.back().turn == 1);
        CHECK(view.eventTexts.back().team == 0);
        CHECK(!contains(view.eventTexts.back().text, "[Ход"));
        CHECK(!contains(view.eventTexts.back().text, "[Синие]"));
        CHECK(contains(expected, view.eventTexts.back().text));
        CHECK(rng() == expectedRng());
    }

    void testLiveStatisticsFollowCombat() {
        RecordingView view;
        ConsoleUI ui(view);
        Army a, b;
        a.add(std::make_unique<HeavyUnit>("Брон", 10000, 17, 12, 30));
        a.add(std::make_unique<LightUnit>("Мирн", 10000, 7, 1, 10));
        b.add(std::make_unique<HeavyUnit>("Вейн", 10000, 1, 5, 30));
        BattleEngine engine(a, b, 42);
        presentation::Playback playback;
        int buffs = 0;
        for (int turn = 0; turn < 64; ++turn) {
            ui.showArmies(a, b);
            auto animated = view.frames.back();
            const auto events = engine.nextTurn();
            for (const auto& event : events) {
                const auto step = playback.begin(animated, event);
                playback.commit(animated, step);
                if (event.type == EventType::Buff) ++buffs;
            }
            ui.showArmies(a, b);
            const auto& actual = view.frames.back();
            for (int team = 0; team < 2; ++team) {
                Army& army = team == 0 ? a : b;
                CHECK(animated.armies[team].units.size() == army.size());
                for (std::size_t i = 0; i < army.size(); ++i) {
                    const auto& unit = animated.armies[team].units[i];
                    const auto& refreshed = actual.armies[team].units[i];
                    CHECK(unit.attack == army.at(i)->meleeAttack());
                    CHECK(unit.defense == army.at(i)->defense());
                    CHECK(unit.attack == refreshed.attack && unit.defense == refreshed.defense);
                    CHECK(unit.name == refreshed.name);
                }
            }
        }
        CHECK(buffs == 4);
        CHECK(view.frames.back().armies[0].units[0].attack == 23);
        CHECK(view.frames.back().armies[0].units[0].defense == 18);
        Army archers, enemy;
        archers.add(std::make_unique<Archer>("Дарр", 33, 6, 27, 5, 4, 18));
        ui.showArmies(archers, enemy);
        const auto& shot = view.frames.back().armies[0].units[0];
        CHECK(shot.attack == 6 && shot.defense == 4 && shot.rangedAttack == 27);
        const auto lightAbility = specialActionDescription(UnitKind::Light, 0, 0);
        CHECK(contains(lightAbility, "Снаряжение") && contains(lightAbility, "25%"));
        CHECK(contains(lightAbility, "тяжёлому соседу") && contains(lightAbility, "на армию за ход"));
    }

    void testClosingViewStopsRunnerAtTurnBoundary() {
        const auto catalog = UnitCatalog::loadFromFile("data/units.txt");
        ArmyGenerator generator(catalog);
        std::mt19937 armyRng(51), expectedRng(51), logRng(42);
        Army a = generator.generate(70, armyRng), b = generator.generate(70, armyRng);
        Army expectedA = generator.generate(70, expectedRng);
        Army expectedB = generator.generate(70, expectedRng);
        BattleEngine engine(a, b, 42), expectedEngine(expectedA, expectedB, 42);
        RecordingView view;
        view.closeAfterFrame = true;
        ConsoleUI ui(view);
        bool closed = false;
        try { BattleRunner(ui).run(engine, a, b, logRng); }
        catch (const ViewClosed&) { closed = true; }
        CHECK(closed);
        CHECK(view.frames.size() == 2);
        expectedEngine.nextTurn();
        std::istringstream in;
        std::ostringstream actual, expected;
        ConsoleUI actualUi(in, actual), expectedUi(in, expected);
        actualUi.showArmies(a, b);
        expectedUi.showArmies(expectedA, expectedB);
        CHECK(actual.str() == expected.str());
    }

    void testMenuSendsExplicitStagesToView() {
        RecordingView view;
        view.numbers = { 40, 42 };
        view.actions = {1,1,1,50, 1,30,1,30,1,0,0};
        ConsoleUI ui(view);
        const auto catalog = UnitCatalog::loadFromFile("data/units.txt");
        Menu(ui, catalog, "build/ui-menu-tests/autosave.txt").run();
        auto stages=view.stages;
        stages.erase(std::unique(stages.begin(),stages.end()),stages.end());
        CHECK((stages==std::vector<ViewStage>{ViewStage::MainMenu,ViewStage::Setup,ViewStage::Recruitment,
            ViewStage::Battle,ViewStage::Result,ViewStage::MainMenu}));
        CHECK(view.frames.size() >= 2);
        CHECK(!view.frames.front().finished);
        CHECK(view.frames.back().finished);
    }

    void testArcherMissAfterTargetDeathIsQuiet() {
        Army a, b;
        a.add(std::make_unique<HeavyUnit>("Передний", 100, 100, 0, 30));
        a.add(std::make_unique<Archer>("Без живой цели", 16, 4, 11, 2, 0, 18));
        b.add(std::make_unique<LightUnit>("Павший", 1, 1, 0, 10));
        b.add(std::make_unique<LightUnit>("Второй", 100, 1, 0, 10));
        std::istringstream input; std::ostringstream output;
        ConsoleUI ui(input, output);
        ui.showArmies(a, b);
        output.str(""); output.clear();
        BattleEngine engine(a, b, 42);
        const auto events = engine.nextTurn();
        CHECK(std::any_of(events.begin(), events.end(), [](const BattleEvent& e) {
            return e.type == EventType::Miss && e.actor == "Без живой цели";
        }));
        std::mt19937 phrases(8), expected(8);
        ui.showEvents(events, phrases);
        CHECK(!contains(output.str(), "Без живой цели"));
        CHECK(contains(output.str(), "Павший"));
        for (const auto& event : events) EventFormatter::format(event, expected, false);
        CHECK(phrases() == expected());
    }

    void testObserverOptionsAndAbsorbedHits() {
        std::istringstream input("l\nf\n[\n\n]\n\nf\n\n");
        std::ostringstream output;
        ConsoleUI ui(input, output);
        std::mt19937 rng(7);
        Army blue, red;
        blue.add(std::make_unique<LightUnit>("Боец", 4, 2, 0, 10));
        red.add(std::make_unique<GulyayGorodAdapter>("Укрепление", 42));
        ui.showArmies(blue, red);
        CHECK(ui.waitForTurn(BattleMode::Manual) == TurnAction::Next);
        output.str("");
        const int durability = red.front()->hp();
        red.front()->takeDamage(1);
        CHECK(durability == red.front()->hp());
        ui.showEvents({{EventType::Melee, 1, 0, "Боец", "Укрепление", 0, durability}}, rng);
        CHECK(contains(output.str(), "Удар по «Укрепление»: сила 1, здоровье " +
              std::to_string(durability) + " → " + std::to_string(durability)));
        CHECK(!contains(output.str(), "\a"));

        CHECK(ui.waitForTurn(BattleMode::Manual) == TurnAction::Next); // redo the sound option
        output.str("");
        blue.front()->takeDamage(12);
        blue.removeDead(); // observer delivery must not dereference this fighter again
        const BattleEvent lethal{EventType::Shot, 2, 1, "Стрелок", "Боец", 4, 0};
        ui.showEvents({lethal}, rng);
        CHECK(contains(output.str(), "сила 12, здоровье 4 → 0"));
        CHECK(contains(output.str(), "\a"));
        CHECK(ui.waitForTurn(BattleMode::Manual) == TurnAction::Next);
        output.str("");
        ui.showEvents({lethal}, rng); // replaying an event alone is not a second hit
        CHECK(!contains(output.str(), "Удар по «") && !contains(output.str(), "\a"));
    }

    void testNewCloneHitBeforeTheNextSnapshot() {
        bool shotClone = false;
        for (unsigned seed = 0; seed < 100 && !shotClone; ++seed) {
            std::istringstream input("l\nf\n\n");
            std::ostringstream output;
            ConsoleUI ui(input, output);
            Army blue, red;
            blue.add(std::make_unique<LightUnit>("Передний", 30, 2, 0, 10));
            blue.add(std::make_unique<Archer>("Стрелок", 16, 1, 50, 20, 0, 18));
            red.add(std::make_unique<LightUnit>("Копируемый", 20, 1, 0, 10));
            red.add(std::make_unique<Mage>("Маг", 14, 1, 100, 4, 0, 25));
            ui.showArmies(blue, red);
            CHECK(ui.waitForTurn(BattleMode::Manual) == TurnAction::Next);
            BattleEngine engine(blue, red, seed);
            const auto turn = engine.nextTurn();
            const auto shot = std::find_if(turn.begin(), turn.end(), [](const auto& event) {
                return event.type == EventType::Shot && event.target == "Копируемый [Клон 1]";
            });
            if (shot == turn.end()) continue;
            shotClone = true;
            output.str("");
            std::mt19937 rng(5);
            ui.showEvents(turn, rng);
            const auto text = output.str();
            const std::string label = "Удар по «Копируемый [Клон 1]»";
            CHECK(contains(text, label) && text.find(label) == text.rfind(label));
            CHECK(std::count(text.begin(), text.end(), '\a') == 1);
        }
        CHECK(shotClone);
    }

    void testQuietEventsAndCloneJournal() {
        std::istringstream input;
        std::ostringstream output;
        ConsoleUI ui(input, output);
        std::vector<BattleEvent> events{{EventType::OutOfRange, 1, 0, "Тихий лучник"},
            {EventType::CloneFailed, 1, 0, "Тихий маг", "Цель"},
            {EventType::Shot, 1, 1, "Стрелок", "Цель", 3, 7}};
        std::mt19937 rng(42), expected(42);
        ui.showEvents(events, rng);
        for (const auto& event : events) EventFormatter::format(event, expected, false);
        CHECK(rng() == expected());
        CHECK(!contains(output.str(), "Тихий лучник") && !contains(output.str(), "Тихий маг"));
        CHECK(contains(output.str(), "Стрелок"));
        Army army, enemy;
        army.add(std::make_unique<LightUnit>("Дарр", 20, 7, 1, 10));
        army.add(std::make_unique<Mage>("Маг", 14, 2, 100, 1, 0, 25));
        enemy.add(std::make_unique<LightUnit>("Враг", 20, 7, 1, 10));
        ui.showArmies(army, enemy);
        std::mt19937 battle(9);
        auto* mage = dynamic_cast<Mage*>(army.at(1));
        auto created = mage->cast(army, 1, battle);
        CHECK(created.success && created.cloneName == "Дарр [Клон 1]");
        ui.showEvents({{EventType::Clone, 2, 0, "Маг", created.target}}, rng);
        CHECK(contains(output.str(), "— «Дарр [Клон 1]»."));
        ui.showArmies(army, enemy);
        army.at(1)->takeDamage(100);
        army.removeDead();
        created = mage->cast(army, 1, battle);
        ui.showEvents({{EventType::Clone, 3, 0, "Маг", created.target}}, rng);
        CHECK(contains(output.str(), "— «Дарр [Клон 2]»."));
    }

}  // namespace

int main() {
    testNewCloneHitBeforeTheNextSnapshot();
    testObserverOptionsAndAbsorbedHits();
    testQuietEventsAndCloneJournal();
    testArcherMissAfterTargetDeathIsQuiet();
    testFormatter();
    testInput();
    testMenu();
    testRunnerUsesEngineAndLeavesInputAlone();
    testViewOwnsSnapshotsAndReceivesFormattedEvents();
    testLiveStatisticsFollowCombat();
    testClosingViewStopsRunnerAtTurnBoundary();
    testMenuSendsExplicitStagesToView();
    std::cout << (failures == 0 ? "All UI tests passed\n" : "UI tests failed\n");
    return failures == 0 ? 0 : 1;
}
