#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include "Event.h"
#include "View.h"
#include "UnitDecorator.h"
#include "CloneIdentity.h"
#include "CloneEventData.h"
#include "BattleMotion.h"

namespace presentation {
struct Slot {
    int team = -1;
    int index = -1;
    bool valid() const {
        return team >= 0 && team < 2 && index >= 0;
    }
};

inline float duration(EventType type) {
    switch (type) {
    case EventType::Melee:
        return .78f;
    case EventType::Shot:
        return .95f;
    case EventType::Heal:
        return 1.05f;
    case EventType::Clone:
        return 1.2f;
    case EventType::CloneFailed:
        return .75f;
    case EventType::Buff:
        return .9f;
    case EventType::Death:
        return .6f;
    case EventType::Promote:
        return .55f;
    case EventType::BattleEnd:
        return 1.0f;
    case EventType::Miss:
    case EventType::OutOfRange:
        return .42f;
    }
    return .7f;
}

struct Step {
    BattleEvent event;
    Slot actor, target;
    UnitKind subjectKind = UnitKind::Light;
    int fromIndex = -1;
    std::optional<UnitSnapshot> clone;
    std::array<std::vector<std::size_t>, 2> previousIndices;
    bool visible = true;
    bool movesFormation() const {
        for (const auto& army : previousIndices)
            for (std::size_t i = 0; i < army.size(); ++i)
                if (army[i] != i) return true;
        return false;
    }
    float elapsed = 0.f;
    bool committed = false;
    float progress() const {
        return std::clamp(elapsed / duration(event.type), 0.f, 1.f);
    }
    bool finished() const {
        return progress() >= 1.f;
    }
    // One impact per event, even if a slow frame crosses both impact and finish.
    bool advance(float seconds) {
        if (!std::isfinite(seconds) || seconds < 0.f)
            return false;
        elapsed = std::min(duration(event.type), elapsed + seconds);
        if (!committed && progress() >= .5f) {
            committed = true;
            return true;
        }
        return false;
    }
};

inline bool defeated(const UnitSnapshot& unit) {
    return unit.defeated || (unit.detailsKnown && unit.hp <= 0);
}
inline float formationIndex(const Step& step, int team, std::size_t index) {
    const auto& previous = step.previousIndices[team];
    if (index >= previous.size()) return static_cast<float>(index);
    return static_cast<float>(index) + (static_cast<float>(previous[index]) - index) *
                                      (1 - smooth(step.progress()));
}

inline Slot actorSlot(const Step& step) {
    auto slot = step.actor;
    if (step.event.type == EventType::Clone && step.committed && slot.valid()) ++slot.index;
    return slot;
}
inline Slot targetSlot(const Step& step) {
    auto slot = step.target;
    if (step.event.type == EventType::Clone && step.committed && slot.valid() &&
        slot.index >= step.actor.index) ++slot.index;
    return slot;
}

// Reuse the decorators' actual bonuses rather than copying combat numbers into the view.
inline void applyEquipment(UnitSnapshot& unit, const std::string& equipment) {
    if (equipment.empty())
        return;
    const auto suffix = " [" + equipment + "]";
    if (unit.name.find(suffix) != std::string::npos)
        return;
    if (unit.kind == UnitKind::Heavy) {
        for (const auto kind : {BuffKind::Helmet, BuffKind::Shield, BuffKind::Spear, BuffKind::Horse}) {
            if (equipment != buffName(kind))
                continue;
            auto decorated = decorate(
                std::make_unique<HeavyUnit>(unit.name, unit.maxHp, unit.attack, unit.defense, unit.cost),
                kind);
            unit.attack = decorated->meleeAttack();
            unit.defense = decorated->defense();
            break;
        }
    }
    unit.name += suffix;
}

class Playback {
    int turn_ = -1;
    std::array<Slot, 2> lastHit_{};
    std::array<bool, 2> meleeDone_{};
    std::array<std::size_t, 2> shooters_{{1, 1}}, casters_{{1, 1}};
    static int find(const ArmySnapshot& army, const std::string& name, std::size_t start = 0,
                    int preferredHp = -1, std::optional<UnitKind> kind = {}) {
        int fallback = -1;
        for (auto i = start; i < army.units.size(); ++i) {
            if (army.units[i].name != name || (kind && (army.units[i].kind != *kind || defeated(army.units[i]))))
                continue;
            if (fallback < 0)
                fallback = static_cast<int>(i);
            if (preferredHp < 0 || army.units[i].hp == preferredHp)
                return static_cast<int>(i);
        }
        return fallback;
    }

public:
    void reset() {
        turn_ = -1;
        lastHit_ = {};
        meleeDone_ = {};
        shooters_ = {{1, 1}};
        casters_ = {{1, 1}};
    }
    // Keep each survivor's old position, including deaths behind the front line.
    static Step cleanup(BattleSnapshot& frame, int turn = 0) {
        Step step;
        step.event = {EventType::Promote, turn, -1};
        for (int team = 0; team < 2; ++team) {
            auto& units = frame.armies[team].units;
            if (std::none_of(units.begin(), units.end(), defeated)) continue;
            auto& previous = step.previousIndices[team];
            for (std::size_t i = 0; i < units.size(); ++i)
                if (!defeated(units[i])) previous.push_back(i);
            units.erase(std::remove_if(units.begin(), units.end(), defeated), units.end());
            frame.armies[team].totalCost = 0;
            for (const auto& unit : units) frame.armies[team].totalCost += unit.cost;
        }
        return step;
    }
    template<class Event> Step begin(BattleSnapshot& frame, const Event& event) {
        if (turn_ != event.turn) {
            reset();
            turn_ = event.turn;
        }
        Step step;
        step.event = event;
        step.visible = visibleBattleEvent(event.type);
        if (event.team < 0 || event.team > 1)
            return step;
        const auto team = event.team;
        if (event.type == EventType::Promote) {
            step.fromIndex = find(frame.armies[team], event.actor);
            step.previousIndices = cleanup(frame, event.turn).previousIndices;
        }
        const auto& own = frame.armies[team];
        const auto exactIndex = [](const ArmySnapshot& army, int index, const std::string& name) {
            return index >= 0 && static_cast<std::size_t>(index) < army.units.size() &&
                army.units[static_cast<std::size_t>(index)].name == name;
        };
        const bool exactActor = exactIndex(own, event.actorIndex, event.actor);
        const bool frontMiss = event.type == EventType::Miss && (exactActor
            ? defeated(own.units[static_cast<std::size_t>(event.actorIndex)])
            : !meleeDone_[team] && !own.units.empty() && own.units.front().name == event.actor &&
                defeated(own.units.front()));
        const bool shot = event.type == EventType::Shot || event.type == EventType::OutOfRange ||
                          (event.type == EventType::Miss && !frontMiss);
        const bool cast = event.type == EventType::Heal || event.type == EventType::Clone ||
                          event.type == EventType::CloneFailed;
        const auto start = shot ? shooters_[team] : cast ? casters_[team] : 0;
        const auto actingKind = shot ? std::optional<UnitKind>(UnitKind::Archer)
                              : event.type == EventType::Heal ? std::optional<UnitKind>(UnitKind::Healer)
                              : cast ? std::optional<UnitKind>(UnitKind::Mage) : std::nullopt;
        int actor = exactActor ? event.actorIndex : find(frame.armies[team], event.actor, start,
                         event.type == EventType::Death ? 0 : -1, actingKind);
        if (!exactActor && event.type == EventType::Death && lastHit_[team].valid()) {
            const auto i = static_cast<std::size_t>(lastHit_[team].index);
            if (i < frame.armies[team].units.size() && frame.armies[team].units[i].name == event.actor)
                actor = lastHit_[team].index;
        }
        step.actor = {team, actor};
        if (event.type == EventType::Melee || frontMiss) meleeDone_[team] = true;
        if (event.type == EventType::Miss && !frontMiss) step.visible = false;
        if (actor >= 0 && shot)
            shooters_[team] = static_cast<std::size_t>(actor + 1);
        if (actor >= 0 && cast)
            casters_[team] = static_cast<std::size_t>(actor + 1);
        const bool enemy = event.type == EventType::Melee || event.type == EventType::Shot;
        const int targetTeam = enemy ? 1 - team : team;
        // Events identify units by copied names, not object addresses. Health helps
        // distinguish same-name targets; the authoritative next frame always wins.
        const auto& targetArmy = frame.armies[targetTeam];
        step.target = {targetTeam, exactIndex(targetArmy, event.targetIndex, event.target)
            ? event.targetIndex : find(targetArmy, event.target, 0,
                                        enemy ? event.hpLeft + event.damage : -1)};
        if (event.type == EventType::Clone) {
            const auto data = cloneData(event);
            if (data.sourceIndex >= 0 && static_cast<std::size_t>(data.sourceIndex) < own.units.size() &&
                (!data.name.empty() || data.hp > 0))
                step.target = {team, data.sourceIndex};
            else {
                const int range = actor >= 0 ? own.units[static_cast<std::size_t>(actor)].abilityRange : 0;
                int matches = 0, selected = -1;
                for (std::size_t i = 0; i < own.units.size(); ++i) {
                    const auto& unit = own.units[i];
                    if (range > 0 && FormationStrategy::forKind(own.formation).distance(i, actor, own.units.size())
                                       > static_cast<std::size_t>(range)) continue;
                    if (unit.name != event.target || defeated(unit) ||
                        (unit.kind != UnitKind::Light && unit.kind != UnitKind::Archer)) continue;
                    ++matches;
                    selected = static_cast<int>(i);
                }
                step.target = {team, matches == 1 ? selected : -1};
            }
            UnitSnapshot copy{UnitKind::Light, "", 0, 0, 0};
            copy.detailsKnown = false;
            if (step.target.valid()) copy = own.units[static_cast<std::size_t>(step.target.index)];
            copy.name = data.name.empty() ? cloneidentity::numbered(event.target, own.clonesCreated + 1)
                                          : data.name;
            if (data.hp > 0 && copy.detailsKnown) copy.hp = data.hp;
            step.clone = copy;
        }
        if (step.target.valid())
            step.subjectKind =
                frame.armies[targetTeam].units[static_cast<std::size_t>(step.target.index)].kind;
        return step;
    }
    void commit(BattleSnapshot& frame, const Step& step) {
        const auto& e = step.event;
        auto at = [&](Slot slot) -> UnitSnapshot* {
            if (!slot.valid() || static_cast<std::size_t>(slot.index) >= frame.armies[slot.team].units.size())
                return nullptr;
            return &frame.armies[slot.team].units[static_cast<std::size_t>(slot.index)];
        };
        if (e.type == EventType::Melee || e.type == EventType::Shot) {
            if (auto unit = at(step.target)) {
                unit->hp = std::max(0, e.hpLeft);
                unit->defeated = unit->hp <= 0;
            }
            if (step.target.valid())
                lastHit_[step.target.team] = step.target;
        } else if (e.type == EventType::Heal) {
            if (auto unit = at(step.target))
                unit->hp = std::min(unit->maxHp, unit->hp + e.restored);
        } else if (e.type == EventType::Death) {
            if (auto unit = at(step.actor)) {
                unit->hp = 0;
                unit->defeated = true;
            }
        } else if (e.type == EventType::Buff) {
            if (auto unit = at(step.target))
                applyEquipment(*unit, e.buff);
        } else if (e.type == EventType::Clone) {
            if (step.actor.valid() && step.clone) {
                auto& army = frame.armies[step.actor.team];
                const auto& copy = *step.clone;
                army.clonesCreated = std::max(army.clonesCreated + 1, cloneidentity::parse(copy.name).number);
                army.units.insert(army.units.begin() + step.actor.index, copy);
                army.totalCost += copy.cost;
                ++casters_[step.actor.team];
            }
        }
    }
};
} // namespace presentation
