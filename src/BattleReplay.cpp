#include "BattleReplay.h"
#include "UnitFactory.h"

void BattleSession::setFormation(Formation formation) {
    armyA->setFormation(formation);
    armyB->setFormation(formation);
}

SharedFormationCommand::SharedFormationCommand(const BattleSession& session, const SaveData& data, Formation next)
    : turn_(session.turn), previous_(session.armyA->formation()), next_(next) {
    const auto entry = data.reformations.find(turn_);
    if (entry != data.reformations.end()) previousEntry_ = entry->second;
    // При переходе со старого смешанного строя общий исходный строй берём у синих.
    else if (session.armyB->formation() != previous_) previousEntry_ = previous_;
}

void SharedFormationCommand::execute(BattleSession& session, SaveData& data) const {
    if (session.turn != turn_) throw DataError("перестроение относится к другому ходу");
    data.reformations[turn_] = next_;
    session.setFormation(next_);
}

void SharedFormationCommand::undo(BattleSession& session, SaveData& data) const {
    if (session.turn != turn_) throw DataError("перестроение относится к другому ходу");
    if (previousEntry_) data.reformations[turn_] = *previousEntry_;
    else data.reformations.erase(turn_);
    session.setFormation(previous_);
}

BattleSession BattleReplay::replay(const SaveData& data,
    const std::vector<std::shared_ptr<DamageObserver>>& observers) {
    if (data.phase == SavePhase::Recruitment) {
        throw DataError("в фазе закупки боя ещё нет, восстанавливать нечего");
    }
    auto build = [](const std::vector<UnitRecord>& records) {
        auto army = std::make_unique<Army>();
        for (const UnitRecord& r : records) {
            army->add(UnitFactory::create(r.spec, r.name));
        }
        return army;
    };

    BattleSession session;
    session.armyA = build(data.armyA);
    session.armyB = build(data.armyB);
    session.armyA->setFormation(data.formations[0]);
    session.armyB->setFormation(data.formations[1]);
    session.engine = std::make_unique<BattleEngine>(*session.armyA, *session.armyB, data.seed);

    for (int t = 0; t <= data.turn; ++t) {
        const auto change = data.reformations.find(t);
        if (change != data.reformations.end()) {
            session.setFormation(change->second);
        }
        if (t == data.turn) break;
        if (session.engine->finished()) {
            throw DataError("сохранение повреждено: бой закончился на ходу " + std::to_string(t) +
                            ", а в файле записан ход " + std::to_string(data.turn));
        }
        session.engine->nextTurn();
        session.engine->clearHistory();
    }
    for (const auto& observer : observers) session.engine->subscribeDamage(observer);
    session.turn = data.turn;
    return session;
}
