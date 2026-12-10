#include "ArmyBuilder.h"
#include "ArmyGenerator.h"
#include "UnitFactory.h"

namespace {

const UnitSpec* findSpec(const UnitCatalog& catalog, UnitKind kind) {
    for (const UnitSpec& spec : catalog.specs()) {
        if (spec.kind == kind) {
            return &spec;
        }
    }
    return nullptr;
}

}  // namespace

ArmyBuilder::ArmyBuilder(UnitCatalog catalog, int costLimit)
    : catalog_(std::move(catalog)), costLimit_(costLimit) {}

ArmyBuilder ArmyBuilder::restore(UnitCatalog catalog, int costLimit,
                                 std::vector<UnitRecord> units, Formation formation) {
    ArmyBuilder builder(std::move(catalog), costLimit);
    builder.state_.formation = formation;
    for (UnitRecord& record : units) {
        // Тот же canAfford, что и при обычной покупке
        if (!ArmyGenerator::canAfford(builder.state_.spent, record.spec.cost, costLimit)) {
            throw DataError("состав в сохранении не помещается в лимит " +
                            std::to_string(costLimit));
        }
        builder.state_.spent += record.spec.cost;
        builder.state_.units.push_back(std::move(record));
    }
    return builder;
}

bool ArmyBuilder::canBuy(UnitKind kind) const {
    const UnitSpec* spec = findSpec(catalog_, kind);
    return spec != nullptr && ArmyGenerator::canAfford(state_.spent, spec->cost, costLimit_);
}

BuildResult ArmyBuilder::buy(UnitKind kind, std::mt19937& rng) {
    const UnitSpec* spec = findSpec(catalog_, kind);
    if (spec == nullptr) {
        return BuildResult::UnknownKind;
    }
    // Правило лимита то же, что у генератора: копии условия нет
    if (!ArmyGenerator::canAfford(state_.spent, spec->cost, costLimit_)) {
        return BuildResult::NotEnoughBudget;
    }
    auto next = state_;
    next.units.push_back({*spec, ArmyGenerator::randomName(rng)});
    next.spent += spec->cost;
    execute(std::move(next));
    return BuildResult::Ok;
}

BuildResult ArmyBuilder::remove(std::size_t index) {
    if (index >= state_.units.size()) {
        return BuildResult::BadPosition;
    }
    auto next = state_;
    next.spent -= next.units[index].spec.cost;
    next.units.erase(next.units.begin() + static_cast<std::ptrdiff_t>(index));
    execute(std::move(next));
    return BuildResult::Ok;
}

BuildResult ArmyBuilder::move(std::size_t from, std::size_t to) {
    if (from >= state_.units.size() || to >= state_.units.size()) {
        return BuildResult::BadPosition;
    }
    if (from == to) return BuildResult::Ok;
    auto next = state_;
    UnitRecord record = std::move(next.units[from]);
    next.units.erase(next.units.begin() + static_cast<std::ptrdiff_t>(from));
    next.units.insert(next.units.begin() + static_cast<std::ptrdiff_t>(to), std::move(record));
    execute(std::move(next));
    return BuildResult::Ok;
}

void ArmyBuilder::execute(Draft next) {
    if (!canRedo()) history_.push_back({std::move(next)});
    else {
        history_[cursor_] = {std::move(next)};
        history_.resize(cursor_ + 1);
    }
    history_[cursor_++].execute(state_);
}

bool ArmyBuilder::undo() {
    if (!canUndo()) return false;
    history_[--cursor_].undo(state_);
    return true;
}

bool ArmyBuilder::redo() {
    if (!canRedo()) return false;
    history_[cursor_++].redo(state_);
    return true;
}

BuildResult ArmyBuilder::replaceRoster(std::vector<UnitRecord> roster) {
    Draft next{std::move(roster), 0, formation()};
    for (const auto& unit : next.units) {
        if (!ArmyGenerator::canAfford(next.spent, unit.spec.cost, costLimit_))
            return BuildResult::NotEnoughBudget;
        next.spent += unit.spec.cost;
    }
    execute(std::move(next));
    return BuildResult::Ok;
}

void ArmyBuilder::setFormation(Formation formation) {
    if (formation == state_.formation) return;
    auto next = state_;
    next.formation = formation;
    execute(std::move(next));
}

Army ArmyBuilder::build() const {
    Army army;
    army.setFormation(formation());
    for (const UnitRecord& record : state_.units) {
        army.add(UnitFactory::create(record.spec, record.name));
    }
    return army;
}
