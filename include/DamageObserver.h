#pragma once
#include <algorithm>
#include <memory>
#include <vector>

class Unit;

struct DamageNotice {
    const Unit& unit;
    int incoming;
    int hpBefore;
    int hpAfter;
    bool killed() const { return hpBefore > 0 && hpAfter == 0; }
};

class DamageObserver {
public:
    virtual ~DamageObserver() = default;
    virtual void onDamage(const DamageNotice& hit) = 0;
};

// Юнит не владеет журналом или экраном. Копия юнита начинает без подписок.
class DamageObservers {
public:
    DamageObservers() = default;
    DamageObservers(const DamageObservers&) {}
    DamageObservers& operator=(const DamageObservers&) { return *this; }

    void subscribe(const std::shared_ptr<DamageObserver>& observer) {
        if (!observer) return;
        for (const auto& entry : entries_) if (entry.lock() == observer) return;
        entries_.push_back(observer);
    }
    void unsubscribe(const std::shared_ptr<DamageObserver>& observer) {
        entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [&](const auto& entry) {
            return entry.expired() || entry.lock() == observer;
        }), entries_.end());
    }
    void notify(const DamageNotice& hit) {
        entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [](const auto& entry) {
            return entry.expired();
        }), entries_.end());
        const auto snapshot = entries_;
        for (const auto& entry : snapshot)
            if (auto observer = entry.lock()) observer->onDamage(hit);
    }
private:
    std::vector<std::weak_ptr<DamageObserver>> entries_;
};
