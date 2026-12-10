#pragma once
#include <cstddef>
#include <random>
#include <vector>
#include "Army.h"
#include "UnitCatalog.h"

// Причина отказа, а не готовый текст: экран (консоль или окно) сам решает,
// как её показать.
enum class BuildResult { Ok, NotEnoughBudget, UnknownKind, BadPosition };

// Ручная закупка армии. Ничего не печатает и не читает ввод, только хранит
// состав и отвечает на вопросы "можно ли", поэтому подходит любому интерфейсу.
// Состав хранится записями, а не готовыми юнитами: порядок в строю можно менять,
// а настоящий Army строится один раз в конце.
class ArmyBuilder {
public:
    ArmyBuilder(UnitCatalog catalog, int costLimit);

    // Продолжает недособранную армию из сохранения. DataError, если состав
    // не помещается в лимит: такое сохранение повреждено или исправлено вручную.
    static ArmyBuilder restore(UnitCatalog catalog, int costLimit, std::vector<UnitRecord> units,
                               Formation formation = Formation::Column);

    // Покупает юнита выбранного типа в конец строя, имя берёт случайное
    BuildResult buy(UnitKind kind, std::mt19937& rng);
    BuildResult remove(std::size_t index);
    // Переставляет юнита на новое место, остальные сдвигаются
    BuildResult move(std::size_t from, std::size_t to);

    // Хватит ли денег на ещё одного юнита этого типа - для неактивных кнопок
    bool canBuy(UnitKind kind) const;

    const std::vector<UnitRecord>& units() const { return state_.units; }
    const UnitCatalog& catalog() const { return catalog_; }
    int limit() const { return costLimit_; }
    int spent() const { return state_.spent; }
    int remaining() const { return costLimit_ - state_.spent; }

    BuildResult replaceRoster(std::vector<UnitRecord> roster);
    void setFormation(Formation formation);
    Formation formation() const { return state_.formation; }
    bool canUndo() const { return cursor_ > 0; }
    bool canRedo() const { return cursor_ < history_.size(); }
    bool undo();
    bool redo();
    Army build() const;

private:
    UnitCatalog catalog_;
    int costLimit_;
    struct Draft {
        std::vector<UnitRecord> units;
        int spent = 0;
        Formation formation = Formation::Column;
    };
    struct EditCommand {
        Draft alternate;
        void execute(Draft& draft) { std::swap(draft, alternate); }
        void undo(Draft& draft) { execute(draft); }
        void redo(Draft& draft) { execute(draft); }
    };
    void execute(Draft next);
    Draft state_;
    std::vector<EditCommand> history_;
    std::size_t cursor_ = 0;
};
