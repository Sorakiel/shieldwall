#pragma once
#include <cstddef>
#include <random>
#include <string>
#include "Army.h"
#include "Unit.h"

// Маг клонирует своих. Сила - шанс успеха в процентах, дальность - радиус в местах строя.
// Сам не лечится и не клонируется: IHealable и IClonable не реализует.
class Mage : public Unit {
public:
    Mage(std::string name, int maxHp, int melee, int power, int range, int defense, int cost);
    std::unique_ptr<Unit> clone() const override;
    UnitKind kind() const override { return UnitKind::Mage; }
    int meleeAttack() const override { return melee_; }
    int power() const { return power_; }
    int range() const { return range_; }
    std::size_t clonesCreated() const { return clonesCreated_; }

    struct CastResult {
        bool performed = false;   // способность вообще была применена (была цель и право на действие)
        bool success = false;     // бросок на шанс удался и копия появилась
        std::string cloneName;    // имя созданной копии при успехе
        std::string target;       // кого пытались клонировать
        int sourceIndex = -1;     // позиция цели до вставки копии
        int cloneHp = 0;          // текущее здоровье копии в момент создания
    };

    // Особое действие. position - место мага в own. Враг непосредственно перед магом блокирует заклинание.
    // Цель - случайный живой IClonable в радиусе (свой строй, в обе стороны от мага).
    // Копия встаёт перед магом, поэтому маг сдвигается на одно место назад.
    CastResult cast(Army& own, std::size_t position, std::mt19937& rng, Army* enemy = nullptr) const;

private:
    int melee_ = 0, power_ = 0, range_ = 0;
    // All mages in one army receive the same counter on each successful cast.
    mutable std::size_t clonesCreated_ = 0;
};
