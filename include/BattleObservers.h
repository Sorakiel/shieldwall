#pragma once
#include <deque>
#include "DamageObserver.h"
#include "Unit.h"

// Keep values only: the engine removes defeated units before the turn is played.
struct ObservedHit {
    std::string name;
    int incoming, before, after;
};

class HitJournal final : public DamageObserver {
public:
    void onDamage(const DamageNotice& hit) override {
        hits.push_back({hit.unit.name(), hit.incoming, hit.hpBefore, hit.hpAfter});
    }
    std::deque<ObservedHit> hits;
};

class DeathAlert final : public DamageObserver {
public:
    void onDamage(const DamageNotice& hit) override {
        if (hit.killed()) victims.push_back(hit.unit.name());
    }
    std::deque<std::string> victims;
};

struct TeamObservers {
    std::shared_ptr<HitJournal> journal = std::make_shared<HitJournal>();
    std::shared_ptr<DeathAlert> alert = std::make_shared<DeathAlert>();

    void subscribe(Unit& unit) const {
        unit.subscribe(journal);
        unit.subscribe(alert);
    }
    void clear() {
        journal->hits.clear();
        alert->victims.clear();
    }
};
