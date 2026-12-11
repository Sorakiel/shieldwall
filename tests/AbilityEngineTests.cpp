#include <algorithm>
#include <iostream>
#include <sstream>
#include "BattleEngine.h"
#include "BattleReplay.h"
#include "EventFormatter.h"
#include "Healer.h"
#include "GulyayGorodAdapter.h"
#include "Mage.h"
#include "SaveService.h"
#include "TargetSelector.h"
#include "UnitDecorator.h"

namespace {
    int failures = 0;
#define CHECK(value) do { if (!(value)) { ++failures; \
    std::cerr << "FAIL line " << __LINE__ << ": " << #value << '\n'; } } while (false)

    int count(const std::vector<BattleEvent>& events, EventType type, int team = -1) {
        return static_cast<int>(std::count_if(events.begin(), events.end(),
            [=](const BattleEvent& e) { return e.type == type && (team < 0 || e.team == team); }));
    }

    void addFront(Army& army) {
        army.add(std::make_unique<HeavyUnit>("Front", 1000, 1, 100, 1));
    }

    std::string state(Army& army) {
        std::ostringstream out;
        out << static_cast<int>(army.formation()) << '|';
        for (std::size_t i = 0; i < army.size(); ++i) {
            Unit* u = army.at(i);
            out << static_cast<int>(u->kind()) << ':' << u->name() << ':' << u->hp()
                << ':' << u->maxHp() << ':' << u->defense() << ':' << u->meleeAttack();
            if (const auto* mage = dynamic_cast<const Mage*>(u)) out << ':' << mage->clonesCreated();
            if (const auto* archer = dynamic_cast<const Archer*>(u)) out << ':' << archer->range() << ':' << archer->rangedAttack();
            out << ';';
        }
        return out.str();
    }

    bool sameEvents(const std::vector<BattleEvent>& a, const std::vector<BattleEvent>& b) {
        if (a.size() != b.size()) return false;
        for (std::size_t i = 0; i < a.size(); ++i) {
            const auto& x = a[i]; const auto& y = b[i];
            if (x.type != y.type || x.turn != y.turn || x.team != y.team ||
                x.actor != y.actor || x.target != y.target || x.damage != y.damage ||
                x.hpLeft != y.hpLeft || x.restored != y.restored || x.buff != y.buff ||
                x.sourceIndex != y.sourceIndex || x.cloneName != y.cloneName || x.cloneHp != y.cloneHp ||
                x.actorIndex != y.actorIndex || x.targetIndex != y.targetIndex) return false;
        }
        return true;
    }

    void testCastingAndPositions() {
        Army a, b;
        addFront(a); addFront(b);
        a.add(std::make_unique<Archer>("Archer", 100, 1, 1, 10, 100, 1));
        a.add(std::make_unique<Mage>("Mage1", 100, 1, 100, 1, 100, 1));
        a.add(std::make_unique<Mage>("Mage2", 100, 1, 100, 3, 100, 1));
        a.add(std::make_unique<Healer>("Healer", 100, 1, 7, 10, 100, 1));
        BattleEngine engine(a, b, 42);
        const auto events = engine.nextTurn();
        CHECK(count(events, EventType::Clone) == 2);
        CHECK(count(events, EventType::Heal) == 1);
        CHECK(a.size() == 7);
        CHECK(a.at(3)->name() == "Mage1");
        CHECK(a.at(5)->name() == "Mage2");
        CHECK(a.front()->hp() == 1000);
        const auto heal = std::find_if(events.begin(), events.end(),
            [](const BattleEvent& e) { return e.type == EventType::Heal; });
        CHECK(heal != events.end() && heal->restored == 1 && heal->target == "Front");
        bool sawCast = false, sawShot = false;
        for (const auto& e : events) {
            if (e.type == EventType::Clone || e.type == EventType::Heal) {
                sawCast = true; CHECK(!sawShot);
            }
            if (e.type == EventType::Melee) CHECK(!sawCast);
            if (e.type == EventType::Shot) { sawShot = true; CHECK(sawCast); }
        }
    }

    void testFailedAndForbiddenCasting() {
        Army a, b;
        a.add(std::make_unique<Mage>("FrontMage", 100, 1, 100, 10, 100, 1));
        a.add(std::make_unique<Archer>("Target", 100, 1, 1, 1, 100, 1));
        a.add(std::make_unique<Mage>("FailMage", 100, 1, 0, 10, 100, 1));
        a.add(std::make_unique<Mage>("DeadMage", 1, 1, 100, 10, 0, 1));
        a.at(3)->takeDamage(1);
        a.add(std::make_unique<Healer>("DeadHealer", 1, 1, 100, 10, 0, 1));
        a.at(4)->takeDamage(1);
        addFront(b);
        BattleEngine engine(a, b, 7);
        const auto events = engine.nextTurn();
        CHECK(count(events, EventType::Clone) == 0);
        CHECK(count(events, EventType::CloneFailed) == 1);
        CHECK(count(events, EventType::Heal) == 0);

        Army c, d;
        c.add(std::make_unique<Healer>("FrontHealer", 100, 1, 50, 10, 100, 1));
        c.add(std::make_unique<HeavyUnit>("Wounded", 100, 1, 100, 1));
        c.at(1)->takeDamage(20);
        addFront(d);
        BattleEngine frontHealer(c, d, 7);
        CHECK(count(frontHealer.nextTurn(), EventType::Heal) == 0);
        CHECK(c.at(1)->hp() == 80);
    }

    void testBuffLimitAndReset() {
        bool sawBothTeams = false, sawLaterTurn = false;
        for (unsigned seed = 0; seed < 32; ++seed) {
            Army a, b;
            for (Army* army : { &a, &b }) {
                addFront(*army);
                army->add(std::make_unique<LightUnit>("Light1", 100, 1, 100, 1));
                army->add(std::make_unique<HeavyUnit>("Heavy", 100, 1, 100, 1));
                army->add(std::make_unique<LightUnit>("Light2", 100, 1, 100, 1));
            }
            BattleEngine engine(a, b, seed);
            for (int turn = 1; turn <= 4; ++turn) {
                const auto events = engine.nextTurn();
                const int ca = count(events, EventType::Buff, 0);
                const int cb = count(events, EventType::Buff, 1);
                CHECK(ca <= 1 && cb <= 1);
                sawBothTeams |= ca == 1 && cb == 1;
                sawLaterTurn |= turn > 1 && ca + cb > 0;
                bool sawAttack = false;
                for (const auto& e : events) {
                    if (e.type == EventType::Melee) sawAttack = true;
                    if (e.type == EventType::Buff) { CHECK(!sawAttack); CHECK(!e.buff.empty()); }
                }
            }
        }
        CHECK(sawBothTeams && sawLaterTurn);
    }

    void testSaveReplay() {
        Army a, b;
        for (Army* army : { &a, &b }) {
            addFront(*army);
            army->add(std::make_unique<LightUnit>("Light", 100, 1, 100, 1));
            army->add(std::make_unique<Mage>("Mage", 100, 1, 70, 3, 100, 1));
            army->add(std::make_unique<Healer>("Healer", 100, 1, 5, 5, 100, 1));
        }
        // Сохранение хранит исходные армии, seed и число уже сыгранных ходов.
        SaveData save;
        save.seed = 1234;
        save.armyA = SaveService::snapshot(a);
        save.armyB = SaveService::snapshot(b);
        BattleEngine engine(a, b, save.seed);
        for (int i = 0; i < 4; ++i) engine.nextTurn();
        save.turn = 4;
        auto replay = BattleReplay::replay(save);
        CHECK(state(a) == state(*replay.armyA));
        CHECK(state(b) == state(*replay.armyB));
        for (int i = 0; i < 3; ++i) {
            CHECK(sameEvents(engine.nextTurn(), replay.engine->nextTurn()));
            CHECK(state(a) == state(*replay.armyA));
            CHECK(state(b) == state(*replay.armyB));
        }
    }

    void testTurnLimit() {
        Army a, b;
        a.add(std::make_unique<HeavyUnit>("A", 10000, 1, 100, 1));
        b.add(std::make_unique<HeavyUnit>("B", 10000, 1, 100, 1));
        SaveData save;
        save.costLimit = 10;
        save.seed = 77;
        save.armyA = SaveService::snapshot(a);
        save.armyB = SaveService::snapshot(b);
        BattleEngine engine(a, b, save.seed);
        for (int i = 0; i < BattleEngine::MaxTurns - 1; ++i) {
            CHECK(count(engine.nextTurn(), EventType::BattleEnd) == 0);
        }
        CHECK(!engine.finished() && engine.winner() == -1);
        save.turn = BattleEngine::MaxTurns - 1;
        auto replay = BattleReplay::replay(save);
        const auto last = engine.nextTurn();
        CHECK(sameEvents(last, replay.engine->nextTurn()));
        CHECK(engine.finished() && engine.winner() == -2);
        CHECK(!a.isDefeated() && !b.isDefeated());
        CHECK(count(last, EventType::BattleEnd) == 1);
        CHECK(last.back().team == -2 && last.back().turn == BattleEngine::MaxTurns);
        std::mt19937 logRng(1);
        CHECK(EventFormatter::format(last.back(), logRng).find("Ничья") != std::string::npos);
        const auto before = state(a) + state(b);
        CHECK(engine.nextTurn().empty() && engine.runToEnd().empty());
        CHECK(before == state(a) + state(b));

        save.phase = SavePhase::Result;
        save.turn = BattleEngine::MaxTurns;
        std::stringstream file;
        SaveService::write(save, file);
        auto restored = BattleReplay::replay(SaveService::read(file, "turn-limit"));
        CHECK(restored.engine->finished() && restored.engine->winner() == -2);
        CHECK(state(a) == state(*restored.armyA) && state(b) == state(*restored.armyB));

        // Победа на граничном ходу не превращается в ничью.
        Army c, d;
        c.add(std::make_unique<HeavyUnit>("C", 10000, 1, 100, 1));
        d.add(std::make_unique<HeavyUnit>("D", 10000, 1, 100, 1));
        BattleEngine victory(c, d, 1);
        for (int i = 0; i < BattleEngine::MaxTurns - 1; ++i) victory.nextTurn();
        d.front()->takeDamage(d.front()->hp() - 1);
        const auto winEvents = victory.nextTurn();
        CHECK(victory.finished() && victory.winner() == 0);
        CHECK(winEvents.back().type == EventType::BattleEnd && winEvents.back().team == 0);

        Army e, f;
        e.add(std::make_unique<HeavyUnit>("E", 10000, 1, 100, 1));
        f.add(std::make_unique<HeavyUnit>("F", 10000, 1, 100, 1));
        BattleEngine automatic(e, f, 3);
        const auto all = automatic.runToEnd();
        CHECK(automatic.finished() && automatic.winner() == -2);
        CHECK(count(all, EventType::BattleEnd) == 1);
        CHECK(all.back().turn == BattleEngine::MaxTurns);
    }

    void testFortifications() {
        Army a, b;
        a.add(std::make_unique<GulyayGorodAdapter>("A", 42));
        b.add(std::make_unique<GulyayGorodAdapter>("B", 42));
        BattleEngine engine(a, b, 5);
        CHECK(engine.finished() && engine.winner() == -2 && engine.nextTurn().empty());

        Army fighters;
        fighters.add(std::make_unique<HeavyUnit>("Front", 20, 10, 0, 1));
        fighters.add(std::make_unique<Archer>("Rear", 20, 1, 1, 3, 0, 1));
        BattleEngine mixed(fighters, b, 5);
        const auto turn = mixed.nextTurn();
        CHECK(!mixed.finished() && fighters.front()->hp() == 20 && b.front()->hp() == 844);
        CHECK(count(turn, EventType::Melee) == 1 && count(turn, EventType::Shot) == 1);
        for (const auto& e : turn) {
            if (e.type == EventType::Melee) CHECK(e.damage == 6 && e.hpLeft == 844);
            if (e.type == EventType::Shot) CHECK(e.damage == 0 && e.hpLeft == 844);
        }

        Army c, d;
        c.add(std::make_unique<Archer>("Guard", 1, 1, 1, 1, 0, 1));
        c.add(std::make_unique<GulyayGorodAdapter>("C", 42));
        d.add(std::make_unique<GulyayGorodAdapter>("D", 42));
        // Dead fighters still in formation cannot prevent a draw.
        c.front()->takeDamage(1);
        BattleEngine remaining(c, d, 1);
        CHECK(remaining.finished() && remaining.winner() == -2);
    }

    void testCloneEventWithDuplicateNames() {
        Army a, b;
        for (int i = 0; i < 2; ++i)
            a.add(std::make_unique<LightUnit>("Дарр", 20, 1, 0, 1));
        a.at(1)->takeDamage(19);
        a.add(std::make_unique<Mage>("Маг", 20, 1, 100, 1, 0, 1));
        addFront(b);
        BattleEngine engine(a, b, 9);
        const auto events = engine.nextTurn();
        const auto clone = std::find_if(events.begin(), events.end(),
            [](const BattleEvent& e) { return e.type == EventType::Clone; });
        CHECK(clone != events.end());
        if (clone == events.end()) return;
        CHECK(clone->sourceIndex == 1 && clone->target == "Дарр");
        CHECK(clone->cloneHp == 1 && clone->cloneName == "Дарр [Клон 1]");
        CHECK(a.at(2)->hp() == clone->cloneHp && a.at(2)->name() == clone->cloneName);
    }

    void testFormationCombat() {
        // Both armies must attack once with EVERY living fighter facing an enemy.
        for (const auto formation : {Formation::Column, Formation::Triple, Formation::Wall}) {
            Army left, right;
            left.setFormation(formation);
            right.setFormation(formation);
            for (int i = 0; i < 5; ++i) {
                left.add(std::make_unique<HeavyUnit>("Same", 100, 5, 0, 1));
                right.add(std::make_unique<HeavyUnit>("Same", 100, 5, 0, 1));
            }
            BattleEngine allFront(left, right, 0);
            const auto beforeTurn = state(left) + state(right);
            const auto turn = allFront.nextTurn();
            const auto active = left.frontSize();
            CHECK(count(turn, EventType::Melee, 0) == static_cast<int>(active));
            CHECK(count(turn, EventType::Melee, 1) == static_cast<int>(active));
            for (std::size_t i = 0; i < 5; ++i) {
                CHECK(left.at(i)->hp() == (i < active ? 95 : 100));
                CHECK(right.at(i)->hp() == (i < active ? 95 : 100));
            }
            for (int team = 0; team < 2; ++team) {
                std::vector<int> positions;
                for (const auto& event : turn) if (event.type == EventType::Melee && event.team == team) {
                    CHECK(event.actorIndex == event.targetIndex);
                    positions.push_back(event.actorIndex);
                }
                CHECK(positions.size() == active);
                for (std::size_t i = 0; i < positions.size(); ++i)
                    CHECK(positions[i] == static_cast<int>(i));
            }
            CHECK(allFront.undoTurn() && state(left) + state(right) == beforeTurn);
            CHECK(sameEvents(turn, allFront.redoTurn()));
        }
        Army a, b;
        a.setFormation(Formation::Triple);
        b.setFormation(Formation::Triple);
        for (int i = 0; i < 4; ++i) {
            a.add(std::make_unique<HeavyUnit>("A" + std::to_string(i), 100, 7, 0, 1));
            b.add(std::make_unique<HeavyUnit>("B" + std::to_string(i), i == 1 ? 1 : 100, 7, 0, 1));
        }
        const auto before = state(a) + state(b);
        BattleEngine engine(a, b, 0);
        const auto events = engine.nextTurn();
        CHECK(count(events, EventType::Melee, 0) == 3);
        CHECK(count(events, EventType::Death, 1) == 1);
        for (const auto& e : events) if (e.type == EventType::Melee) {
            CHECK(e.actor.back() == e.target.back());
            CHECK(e.actor.back() != '3');
        }
        CHECK(b.size() == 3 && b.at(1)->name() == "B2" && b.at(2)->name() == "B3");
        CHECK(b.row(2) == 0 && b.column(2) == 2);
        CHECK(count(events, EventType::Promote, 1) == 1);
        const auto after = state(a) + state(b);
        CHECK(engine.undoTurn() && state(a) + state(b) == before);
        CHECK(sameEvents(events, engine.redoTurn()) && state(a) + state(b) == after);

        Army wall, column;
        wall.setFormation(Formation::Wall);
        wall.add(std::make_unique<HeavyUnit>("Front", 100, 5, 0, 1));
        wall.add(std::make_unique<Archer>("Reach", 100, 1, 15, 2, 0, 1));
        wall.add(std::make_unique<Archer>("TooFar", 100, 1, 15, 1, 0, 1));
        wall.add(std::make_unique<HeavyUnit>("Wait", 100, 5, 0, 1));
        addFront(column);
        BattleEngine mixed(wall, column, 0);
        const auto mixedEvents = mixed.nextTurn();
        CHECK(count(mixedEvents, EventType::Melee, 0) == 1);
        CHECK(count(mixedEvents, EventType::Shot, 0) == 1);
        CHECK(std::any_of(mixedEvents.begin(), mixedEvents.end(), [](const BattleEvent& e) {
            return e.type == EventType::Shot && e.actor == "Reach" && e.target == "Front";
        }));
        CHECK(wall.at(3)->hp() == 100);

        // From (row 1, col 2), the opposite front col 2 is distance 2;
        // the diagonal col 1 is distance 3, and the rear col 2 is distance 3.
        Army shooter, target;
        shooter.setFormation(Formation::Triple);
        target.setFormation(Formation::Triple);
        for (int i = 0; i < 6; ++i) { addFront(shooter); addFront(target); }
        std::mt19937 rng(3);
        RandomInReach selector;
        CHECK(shooter.distanceToEnemy(5, target, 2) == 2);
        CHECK(shooter.distanceToEnemy(5, target, 1) == 3);
        CHECK(shooter.distanceToEnemy(5, target, 5) == 3);
        for (int i = 0; i < 8; ++i) CHECK(selector.pickFrom(shooter, 5, target, 2, rng) == 2);
        target.at(2)->takeDamage(1000);
        CHECK(selector.pickFrom(shooter, 5, target, 2, rng) == -1);
    }

    struct RecordingObserver : DamageObserver {
        std::vector<std::string> hits;
        void onDamage(const DamageNotice& hit) override {
            hits.push_back(hit.unit.name() + ':' + std::to_string(hit.incoming) + ':' +
                std::to_string(hit.hpBefore) + ':' + std::to_string(hit.hpAfter) + ':' +
                std::to_string(hit.killed()));
        }
    };

    void testBattleCommandsAndDamageObservers() {
        Army a, b;
        a.add(std::make_unique<HeavyUnit>("Heavy", 500, 1, 0, 1));
        a.add(std::make_unique<LightUnit>("Light", 100, 1, 0, 1));
        a.add(std::make_unique<Mage>("Mage", 100, 1, 100, 1, 0, 1));
        a.add(std::make_unique<Archer>("Archer", 100, 1, 8, 10, 0, 1));
        a.add(std::make_unique<Healer>("Healer", 100, 1, 7, 10, 0, 1));
        b.add(std::make_unique<HeavyUnit>("Enemy", 1000, 15, 0, 1));
        b.add(std::make_unique<GulyayGorodAdapter>("Fort", 1));
        b.at(1)->takeDamage(15);
        BattleEngine engine(a, b, 5);
        auto first = std::make_shared<RecordingObserver>();
        auto second = std::make_shared<RecordingObserver>();
        engine.subscribeDamage(first);
        engine.subscribeDamage(first); // idempotent
        engine.subscribeDamage(second);

        const auto initial = state(a) + state(b);
        CHECK(!engine.canUndo() && !engine.canRedo() && !engine.undoTurn() && engine.redoTurn().empty());
        const auto one = engine.nextTurn();
        const auto afterOne = state(a) + state(b);
        const auto hitsOne = first->hits;
        CHECK(!hitsOne.empty() && hitsOne == second->hits);
        CHECK(count(one, EventType::Buff, 0) == 1 && count(one, EventType::Clone, 0) == 1);
        CHECK(count(one, EventType::Heal, 0) == 1 && count(one, EventType::Shot, 0) >= 1);
        CHECK(engine.currentTurn() == 1 && engine.canUndo() && !engine.canRedo());
        first->hits.clear(); second->hits.clear();
        const auto two = engine.nextTurn();
        const auto afterTwo = state(a) + state(b);
        const auto hitsTwo = first->hits;
        CHECK(engine.currentTurn() == 2 && hitsTwo == second->hits);
        CHECK(engine.undoTurn() && engine.currentTurn() == 1 && state(a) + state(b) == afterOne);
        CHECK(engine.undoTurn() && engine.currentTurn() == 0 && state(a) + state(b) == initial);
        CHECK(!engine.canUndo() && engine.canRedo() && first->hits == hitsTwo);
        first->hits.clear(); second->hits.clear();
        CHECK(sameEvents(engine.redoTurn(), one) && state(a) + state(b) == afterOne);
        CHECK(first->hits == hitsOne && second->hits == hitsOne);
        first->hits.clear(); second->hits.clear();
        CHECK(sameEvents(engine.redoTurn(), two) && state(a) + state(b) == afterTwo);
        CHECK(first->hits == hitsTwo && second->hits == hitsTwo);

        CHECK(engine.undoTurn() && engine.canRedo());
        engine.unsubscribeDamage(second);
        second->hits.clear();
        // New execution, not redo, discards the future even with identical RNG.
        CHECK(sameEvents(engine.nextTurn(), two) && !engine.canRedo());
        CHECK(engine.redoTurn().empty() && second->hits.empty());
        CHECK(engine.undoTurn());
        CHECK(sameEvents(engine.redoTurn(), two) && second->hits.empty());

        // A clone inserted in the middle of a three-man formation is subscribed
        // immediately, including after restore. Mage shifts into the next slot.
        Army c, d;
        c.setFormation(Formation::Triple);
        c.add(std::make_unique<LightUnit>("Source", 100, 1, 0, 1));
        c.add(std::make_unique<Mage>("Caster", 100, 1, 100, 1, 0, 1));
        c.add(std::make_unique<HeavyUnit>("Other", 100, 1, 0, 1));
        addFront(d);
        BattleEngine cloning(c, d, 3);
        auto cloneObserver = std::make_shared<RecordingObserver>();
        cloning.subscribeDamage(cloneObserver);
        const auto cloned = cloning.nextTurn();
        CHECK(count(cloned, EventType::Clone, 0) == 1 && c.size() == 4);
        CHECK(c.at(2)->name() == "Caster" && c.row(2) == 0 && c.row(3) == 1);
        CHECK(cloning.undoTurn() && c.size() == 3 && c.at(1)->name() == "Caster");
        CHECK(sameEvents(cloning.redoTurn(), cloned));
        cloneObserver->hits.clear();
        c.at(1)->takeDamage(1);
        CHECK(cloneObserver->hits.size() == 1 && cloneObserver->hits.front().find(c.at(1)->name()) == 0);
    }

    void testFinalTurnAndLoadedSubscribers() {
        Army a, b;
        a.add(std::make_unique<HeavyUnit>("A", 100, 10, 0, 1));
        b.add(std::make_unique<HeavyUnit>("B", 1, 1, 0, 1));
        BattleEngine engine(a, b, 0);
        const auto before = state(a) + state(b);
        const auto all = engine.runToEnd();
        CHECK(engine.finished() && engine.winner() == 0 && engine.currentTurn() == 1);
        CHECK(engine.undoTurn() && !engine.finished() && state(a) + state(b) == before);
        CHECK(sameEvents(engine.redoTurn(), all) && engine.finished() && engine.winner() == 0);

        Army c, d;
        addFront(c); addFront(d);
        c.setFormation(Formation::Triple);
        d.setFormation(Formation::Wall);
        SaveData save;
        save.costLimit = 10; save.seed = 19; save.turn = 1;
        save.armyA = SaveService::snapshot(c); save.armyB = SaveService::snapshot(d);
        save.formations = {c.formation(), d.formation()};
        auto observer = std::make_shared<RecordingObserver>();
        auto loaded = BattleReplay::replay(save, {observer});
        CHECK(loaded.engine->currentTurn() == 1 && !loaded.engine->canUndo());
        CHECK(loaded.armyA->formation() == Formation::Triple && loaded.armyB->formation() == Formation::Wall);
        CHECK(observer->hits.empty()); // no historical notifications during load
        const auto step = loaded.engine->nextTurn();
        const auto hits = observer->hits;
        CHECK(hits.size() == 2);
        CHECK(loaded.engine->undoTurn() && loaded.engine->currentTurn() == 1);
        observer->hits.clear();
        CHECK(sameEvents(loaded.engine->redoTurn(), step) && observer->hits == hits);
    }

    void testFormatting() {
        std::mt19937 rng(1);
        for (EventType type : { EventType::Clone, EventType::CloneFailed, EventType::Heal, EventType::Buff }) {
            BattleEvent event{ type, 2, 0, "Actor", "Target" };
            event.restored = 7;
            event.buff = "Shield";
            const auto text = EventFormatter::format(event, rng);
            CHECK(text.find("Actor") != std::string::npos && text.find("Target") != std::string::npos);
            if (type == EventType::Heal) CHECK(text.find("восстановлено здоровья: 7") != std::string::npos);
            if (type == EventType::Buff) CHECK(text.find("Shield") != std::string::npos);
        }
    }
}

int main() {
    testCastingAndPositions();
    testFailedAndForbiddenCasting();
    testBuffLimitAndReset();
    testSaveReplay();
    testTurnLimit();
    testFortifications();
    testCloneEventWithDuplicateNames();
    testFormationCombat();
    testBattleCommandsAndDamageObservers();
    testFinalTurnAndLoadedSubscribers();
    testFormatting();
    if (failures) return 1;
    std::cout << "Ability engine tests passed\n";
}
