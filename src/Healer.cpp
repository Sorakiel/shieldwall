#include "Healer.h"
#include <vector>

Healer::Healer(std::string name, int maxHp, int melee, int power, int range, int defense, int cost)
    : Unit(std::move(name), maxHp, defense, cost), melee_(melee), power_(power), range_(range) {}

std::unique_ptr<Unit> Healer::clone() const {
    return std::make_unique<Healer>(*this);
}

Healer::HealResult Healer::cast(Army& own, std::size_t position, std::mt19937& rng, Army* enemy) const {
    HealResult result;
    if (position >= own.size() || own.facesEnemy(position, enemy)) return result;   // первый ряд не лечит

    std::vector<std::size_t> candidates;
    for (std::size_t i = 0; i < own.size(); ++i) {
        if (i == position || own.layout().distance(i, position, own.size()) > static_cast<std::size_t>(range_)) continue;
        Unit* unit = own.at(i);
        if (unit->isAlive() && unit->hp() < unit->maxHp() &&
            dynamic_cast<IHealable*>(unit) != nullptr) {
            candidates.push_back(i);
        }
    }
    if (candidates.empty()) return result;

    const auto targetIndex = candidates[rng() % candidates.size()];
    Unit* patient = own.at(targetIndex);
    result.performed = true;
    result.target = patient->name();
    result.targetIndex = static_cast<int>(targetIndex);
    result.restored = dynamic_cast<IHealable*>(patient)->heal(power_);
    return result;
}
