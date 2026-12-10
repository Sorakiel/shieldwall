#include "Army.h"
#include <algorithm>

void Army::add(std::unique_ptr<Unit> unit) {
    if (unit) attachObservers(*unit);
    units_.push_back(std::move(unit));
}

void Army::insert(std::size_t index, std::unique_ptr<Unit> unit) {
    if (index > units_.size()) index = units_.size();
    if (unit) attachObservers(*unit);
    units_.insert(units_.begin() + static_cast<std::ptrdiff_t>(index), std::move(unit));
}

std::unique_ptr<Unit> Army::replace(std::size_t index, std::unique_ptr<Unit> unit) {
    if (unit) attachObservers(*unit);
    std::unique_ptr<Unit> old = std::move(units_.at(index));
    units_[index] = std::move(unit);
    return old;
}

Unit* Army::at(std::size_t i) {
    return units_.at(i).get();
}

Unit* Army::front() {
    return units_.empty() ? nullptr : units_.front().get();
}

std::size_t Army::size() const {
    return units_.size();
}

int Army::indexOf(const Unit* u) const {
    for (std::size_t i = 0; i < units_.size(); ++i) {
        if (units_[i].get() == u) return static_cast<int>(i);
    }
    return -1;
}

void Army::removeDead() {
    units_.erase(
        std::remove_if(units_.begin(), units_.end(),
            [](const std::unique_ptr<Unit>& u) { return !u->isAlive(); }),
        units_.end());
}

bool Army::isDefeated() const {
    return std::none_of(units_.begin(), units_.end(),
        [](const std::unique_ptr<Unit>& u) { return u->isAlive(); });
}

int Army::totalCost() const {
    int sum = 0;
    for (const auto& u : units_) sum += u->cost();
    return sum;
}

void Army::attachObservers(Unit& unit) {
    damageObservers_.erase(std::remove_if(damageObservers_.begin(), damageObservers_.end(),
        [](const auto& entry) { return entry.expired(); }), damageObservers_.end());
    for (const auto& entry : damageObservers_)
        if (auto observer = entry.lock()) unit.subscribe(observer);
}

void Army::subscribeDamage(const std::shared_ptr<DamageObserver>& observer) {
    if (!observer) return;
    for (const auto& entry : damageObservers_)
        if (entry.lock() == observer) return;
    damageObservers_.push_back(observer);
    for (const auto& unit : units_) if (unit) unit->subscribe(observer);
}

void Army::unsubscribeDamage(const std::shared_ptr<DamageObserver>& observer) {
    damageObservers_.erase(std::remove_if(damageObservers_.begin(), damageObservers_.end(),
        [&](const auto& entry) { return entry.expired() || entry.lock() == observer; }),
        damageObservers_.end());
    for (const auto& unit : units_) if (unit) unit->unsubscribe(observer);
}

Army::Snapshot Army::snapshot() const {
    Snapshot result;
    result.formation = formation_;
    result.units.reserve(units_.size());
    for (const auto& unit : units_) result.units.push_back(unit->clone());
    return result;
}

void Army::restore(const Snapshot& snapshot) {
    std::vector<std::unique_ptr<Unit>> restored;
    restored.reserve(snapshot.units.size());
    for (const auto& unit : snapshot.units) {
        auto copy = unit->clone();
        attachObservers(*copy);
        restored.push_back(std::move(copy));
    }
    units_.swap(restored);
    formation_ = snapshot.formation;
}
