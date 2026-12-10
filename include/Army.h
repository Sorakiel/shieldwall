#pragma once
#include <cstddef>
#include <memory>
#include <vector>
#include "Unit.h"
#include "Formation.h"

class Army {
public:
    Formation formation() const { return formation_; }
    void setFormation(Formation value) { formation_ = value; }
    const FormationStrategy& layout() const { return FormationStrategy::forKind(formation_); }
    std::size_t frontSize() const { return std::min(size(), layout().width(size())); }
    std::size_t row(std::size_t index) const { return index / layout().width(size()); }
    std::size_t column(std::size_t index) const { return index % layout().width(size()); }
    // Armies face each other along matching columns, with one cell between fronts.
    std::size_t distanceToEnemy(std::size_t index, const Army& enemy, std::size_t target) const {
        const auto lhs = column(index), rhs = enemy.column(target);
        return row(index) + enemy.row(target) + 1 + (lhs < rhs ? rhs - lhs : lhs - rhs);
    }
    bool facesEnemy(std::size_t index, Army* enemy) const {
        if (index >= frontSize()) return false;
        if (!enemy) return true; // прямой вызов способности предполагает занятый фронт
        return index < enemy->frontSize() && enemy->at(index)->isAlive();
    }
    void add(std::unique_ptr<Unit> unit);   // в конец строя
    // Вставка на место index: тот, кто стоял там, и все за ним сдвигаются назад.
    // Для клонирования магом ("ставит копию перед собой"). index == size() - то же, что add.
    void insert(std::size_t index, std::unique_ptr<Unit> unit);
    // Подмена юнита на месте (для декоратора). Возвращает прежнего, чтобы обернуть его.
    std::unique_ptr<Unit> replace(std::size_t index, std::unique_ptr<Unit> unit);
    Unit* at(std::size_t i);
    Unit* front();                          // units_[0] - даже если он мёртв
    std::size_t size() const;
    int  indexOf(const Unit* u) const;      // -1, если юнита нет в армии
    void removeDead();                      // вызывается ровно один раз за ход
    bool isDefeated() const;                // живых не осталось
    int  totalCost() const;

    // Battle-wide subscriptions apply to current and subsequently inserted units.
    void subscribeDamage(const std::shared_ptr<DamageObserver>& observer);
    void unsubscribeDamage(const std::shared_ptr<DamageObserver>& observer);

    // A memento is independent of the live army and does not own observers.
    struct Snapshot {
        Formation formation = Formation::Column;
        std::vector<std::unique_ptr<Unit>> units;
    };
    Snapshot snapshot() const;
    void restore(const Snapshot& snapshot);

private:
    void attachObservers(Unit& unit);
    Formation formation_ = Formation::Column;
    std::vector<std::unique_ptr<Unit>> units_;
    std::vector<std::weak_ptr<DamageObserver>> damageObservers_;
};
