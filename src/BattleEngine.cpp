#include "BattleEngine.h"

#include <algorithm>
#include <unordered_set>
#include "TargetSelector.h"
#include "Healer.h"
#include "Mage.h"
#include "Unit.h"

namespace {

    using MeleeParticipants = std::unordered_set<const Unit*>;

    // У каждой армии свой лимит: не больше одного успешного бонуса за ход.
    void grantBuffs(Army& army, Army& enemy, BuffGiver& giver, int team, int turn,
        std::mt19937& rng, std::vector<BattleEvent>& events) {
        giver.newTurn();
        for (std::size_t i = 0; i < army.size(); ++i) {
            Unit* unit = army.at(i);
            if (!unit->isAlive() || unit->kind() != UnitKind::Light) continue;
            const auto result = giver.tryGrant(army, i, rng, &enemy);
            if (result.granted) {
                BattleEvent event{ EventType::Buff, turn, team,
                                   result.giver, result.receiver };
                event.buff = buffName(result.buff);
                event.actorIndex = static_cast<int>(i);
                event.targetIndex = result.targetIndex;
                events.push_back(event);
            }
        }
    }

    // После обоих ближних ударов, до стрельбы и уборки погибших.
    void castAbilities(Army& army, Army& enemy, const MeleeParticipants& melee, int team, int turn,
        std::mt19937& rng, std::vector<BattleEvent>& events) {
        for (std::size_t i = 0; i < army.size(); ++i) {
            Unit* unit = army.at(i);
            if (!unit->isAlive() || melee.count(unit)) continue;
            if (Mage* mage = dynamic_cast<Mage*>(unit)) {
                const auto result = mage->cast(army, i, rng, &enemy);
                if (result.performed) {
                    BattleEvent event{ result.success ? EventType::Clone : EventType::CloneFailed,
                                       turn, team, mage->name(), result.target };
                    event.sourceIndex = result.sourceIndex;
                    event.actorIndex = static_cast<int>(i);
                    event.targetIndex = result.sourceIndex;
                    if (result.success) {
                        event.cloneName = result.cloneName;
                        event.cloneHp = result.cloneHp;
                    }
                    events.push_back(event);
                }
                // Копия вставлена перед магом: не даём ему второе действие.
                if (result.success) ++i;
            }
            else if (Healer* healer = dynamic_cast<Healer*>(unit)) {
                const auto result = healer->cast(army, i, rng, &enemy);
                if (result.performed) {
                    BattleEvent event{ EventType::Heal, turn, team,
                                       healer->name(), result.target };
                    event.restored = result.restored;
                    event.actorIndex = static_cast<int>(i);
                    event.targetIndex = result.targetIndex;
                    events.push_back(event);
                }
            }
        }
    }

    int damageOf(int attack, int defense) {
        const int raw = attack - defense;
        return raw < 1 ? 1 : raw;
    }

    int hpLeftOf(const Unit* unit) {
        return unit->hp() < 0 ? 0 : unit->hp();
    }

    int applyHit(Unit& target, int attack) {
        const int before = target.hp();
        target.takeDamage(damageOf(attack, target.defense()));
        return before - hpLeftOf(&target);
    }

    bool hasActiveFighter(Army& army) {
        for (std::size_t i = 0; i < army.size(); ++i) {
            const Unit* unit = army.at(i);
            if (unit->isAlive() && unit->kind() != UnitKind::GulyayGorod) return true;
        }
        return false;
    }

    // Each occupied front cell fights the opposing cell in the same column.
    // No live opponent: wait, or use a special/ranged ability later.
    void meleeStrike(Army& attacker, Army& defender, int attackerTeam, int turn,
        std::vector<BattleEvent>& events, MeleeParticipants& melee) {
        for (std::size_t i = 0; i < attacker.frontSize(); ++i) {
            Unit* actor = attacker.at(i);
            if (actor->kind() == UnitKind::GulyayGorod) continue;
            if (!actor->isAlive()) {
                events.push_back({ EventType::Miss, turn, attackerTeam, actor->name() });
                events.back().actorIndex = static_cast<int>(i);
                continue;
            }
            if (!attacker.facesEnemy(i, &defender)) continue;
            Unit* target = defender.at(i);
            melee.insert(actor);
            const int dmg = applyHit(*target, actor->meleeAttack());
            events.push_back({ EventType::Melee, turn, attackerTeam,
                              actor->name(), target->name(), dmg, hpLeftOf(target) });
            events.back().actorIndex = static_cast<int>(i);
            events.back().targetIndex = static_cast<int>(i);
            if (!target->isAlive()) {
                events.push_back({ EventType::Death, turn, 1 - attackerTeam, target->name() });
                events.back().actorIndex = static_cast<int>(i);
            }
        }
    }

    // An archer cannot both shoot and fight in melee in one turn.
    // A front archer with no opposing fighter may shoot another reachable cell.
    void rangedStrike(Army& shooter, Army& target, const MeleeParticipants& melee, int shooterTeam, int turn,
        std::mt19937& rng, std::vector<BattleEvent>& events) {
        RandomInReach selector;
        for (std::size_t i = 0; i < shooter.size(); ++i) {
            Unit* unit = shooter.at(i);
            if (!unit->isAlive()) continue;                  // убитый лучник не стреляет
            if (melee.count(unit) || shooter.facesEnemy(i, &target)) continue;
            Archer* archer = dynamic_cast<Archer*>(unit);
            if (!archer) continue;

            if (archer->range() < 1 || shooter.row(i) + 1 > static_cast<std::size_t>(archer->range())) {
                events.push_back({ EventType::OutOfRange, turn, shooterTeam,
                                  unit->name(), "", 0, 0 });
                events.back().actorIndex = static_cast<int>(i);
                continue;
            }

            const int pick = selector.pickFrom(shooter, i, target, static_cast<std::size_t>(archer->range()), rng);
            if (pick < 0) {
                events.push_back({ EventType::Miss, turn, shooterTeam,
                                  unit->name(), "", 0, 0 });
                events.back().actorIndex = static_cast<int>(i);
                continue;
            }

            Unit* tgt = target.at(static_cast<std::size_t>(pick));
            const int dmg = applyHit(*tgt, archer->rangedAttack());
            events.push_back({ EventType::Shot, turn, shooterTeam,
                              unit->name(), tgt->name(), dmg, hpLeftOf(tgt) });
            events.back().actorIndex = static_cast<int>(i);
            events.back().targetIndex = pick;
            if (!tgt->isAlive()) {
                events.push_back({ EventType::Death, turn, 1 - shooterTeam,
                                  tgt->name(), "", 0, 0 });
                events.back().actorIndex = pick;
            }
        }
    }

    // Compaction preserves roster order. One Promote per changed front lets
    // presentation animate the entire compaction, including rear positions.
    void cleanup(Army& a, Army& b, int turn, std::vector<BattleEvent>& events) {
        auto compact = [&](Army& army, int team) {
            std::size_t firstVacant = army.frontSize();
            for (std::size_t i = 0; i < army.frontSize(); ++i) {
                if (!army.at(i)->isAlive()) { firstVacant = i; break; }
            }
            army.removeDead();
            if (firstVacant < army.frontSize())
                events.push_back({ EventType::Promote, turn, team, army.at(firstVacant)->name() });
        };
        compact(a, 0);
        compact(b, 1);
    }

}  // namespace

BattleEngine::BattleEngine(Army& a, Army& b, std::uint32_t seed)
    : a_(a), b_(b), rng_(seed) {
}

void BattleEngine::subscribeDamage(const std::shared_ptr<DamageObserver>& observer) {
    a_.subscribeDamage(observer);
    b_.subscribeDamage(observer);
}

void BattleEngine::unsubscribeDamage(const std::shared_ptr<DamageObserver>& observer) {
    a_.unsubscribeDamage(observer);
    b_.unsubscribeDamage(observer);
}

BattleEngine::State BattleEngine::capture() const {
    return {a_.snapshot(), b_.snapshot(), rng_, buffsA_, buffsB_, turn_};
}

void BattleEngine::restore(const State& state) {
    a_.restore(state.a);
    b_.restore(state.b);
    rng_ = state.rng;
    buffsA_ = state.buffsA;
    buffsB_ = state.buffsB;
    turn_ = state.turn;
}

BattleEngine::TurnCommand::TurnCommand(BattleEngine& engine)
    : engine_(engine), before_(engine.capture()) {}

std::vector<BattleEvent> BattleEngine::TurnCommand::execute() {
    try {
        return engine_.performTurn();
    } catch (...) {
        engine_.restore(before_);
        throw;
    }
}

void BattleEngine::TurnCommand::undo() {
    engine_.restore(before_);
}

std::vector<BattleEvent> BattleEngine::TurnCommand::redo() {
    // The original state/RNG reproduces exactly the same events and publishes
    // the same damage notifications to the currently subscribed observers.
    engine_.restore(before_);
    return execute();
}

bool BattleEngine::undoTurn() {
    if (!canUndo()) return false;
    history_[cursor_ - 1]->undo();
    --cursor_;
    return true;
}

std::vector<BattleEvent> BattleEngine::redoTurn() {
    if (!canRedo()) return {};
    auto events = history_[cursor_]->redo();
    ++cursor_;
    return events;
}

bool BattleEngine::finished() const {
    return winner() != -1;
}

int BattleEngine::winner() const {
    const bool aDead = a_.isDefeated();
    const bool bDead = b_.isDefeated();
    if (aDead && bDead) return -2;
    if (aDead) return 1;
    if (bDead) return 0;
    // Победа на последнем разрешённом ходу имеет приоритет над лимитом.
    if (turn_ >= MaxTurns || (!hasActiveFighter(a_) && !hasActiveFighter(b_))) return -2;
    return -1;
}

std::vector<BattleEvent> BattleEngine::runToEnd() {
    std::vector<BattleEvent> all;
    while (!finished()) {
        auto turn = nextTurn();
        all.insert(all.end(), turn.begin(), turn.end());
    }
    return all;
}

std::vector<BattleEvent> BattleEngine::nextTurn() {
    if (finished()) return {};
    if (cursor_ == history_.capacity())
        history_.reserve(std::max<std::size_t>(1, history_.capacity() * 2));
    auto command = std::make_unique<TurnCommand>(*this);
    auto events = command->execute();
    // Only a successful new command cuts the abandoned future branch.
    history_.resize(cursor_);
    history_.push_back(std::move(command));
    ++cursor_;
    return events;
}

std::vector<BattleEvent> BattleEngine::performTurn() {
    std::vector<BattleEvent> events;
    if (finished()) return events;   // бой кончился — молча выходим

    ++turn_;

    // Все способности используют тот же генератор, что жребий и стрельба.
    grantBuffs(a_, b_, buffsA_, 0, turn_, rng_, events);
    grantBuffs(b_, a_, buffsB_, 1, turn_, rng_, events);

    // Жребий. rng() % 2 одинаково работает на MSVC и libc++/libstdc++.
    const bool aFirst = (rng_() % 2) == 0;
    MeleeParticipants aMelee, bMelee;

    // Фаза 1: ближний бой.
    if (aFirst) {
        meleeStrike(a_, b_, 0, turn_, events, aMelee);
        meleeStrike(b_, a_, 1, turn_, events, bMelee);
    }
    else {
        meleeStrike(b_, a_, 1, turn_, events, bMelee);
        meleeStrike(a_, b_, 0, turn_, events, aMelee);
    }

    // Завершение фазы 1: способности в порядке жребия.
    if (aFirst) {
        castAbilities(a_, b_, aMelee, 0, turn_, rng_, events);
        castAbilities(b_, a_, bMelee, 1, turn_, rng_, events);
    }
    else {
        castAbilities(b_, a_, bMelee, 1, turn_, rng_, events);
        castAbilities(a_, b_, aMelee, 0, turn_, rng_, events);
    }

    // Фаза 2: стрелки.
    if (aFirst) {
        rangedStrike(a_, b_, aMelee, 0, turn_, rng_, events);
        rangedStrike(b_, a_, bMelee, 1, turn_, rng_, events);
    }
    else {
        rangedStrike(b_, a_, bMelee, 1, turn_, rng_, events);
        rangedStrike(a_, b_, aMelee, 0, turn_, rng_, events);
    }

    // Фаза 3: уборка.
    cleanup(a_, b_, turn_, events);

    if (finished()) {
        events.push_back({ EventType::BattleEnd, turn_, winner(), "", "", 0, 0 });
    }
    return events;
}
