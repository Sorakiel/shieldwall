#pragma once
#include <memory>
#include <optional>
#include "Army.h"
#include "BattleEngine.h"
#include "SaveService.h"

// Восстановленный бой. Армии лежат в куче, потому что BattleEngine хранит на них
// ссылки: при переезде объектов по стеку ссылки бы повисли.
struct BattleSession {
    std::unique_ptr<Army> armyA;
    std::unique_ptr<Army> armyB;
    std::unique_ptr<BattleEngine> engine;
    int turn = 0;
    void setFormation(Formation formation);
};

// Одна команда меняет обе армии на границе хода и историю в сохранении.
class SharedFormationCommand {
public:
    SharedFormationCommand(const BattleSession& session, const SaveData& data, Formation next);
    void execute(BattleSession& session, SaveData& data) const;
    void undo(BattleSession& session, SaveData& data) const;
    void redo(BattleSession& session, SaveData& data) const { execute(session, data); }
private:
    int turn_;
    Formation previous_, next_;
    std::optional<Formation> previousEntry_;
};

class BattleReplay {
public:
    // Строит армии из записей, создаёт движок с сохранённым seed и проигрывает
    // data.turn ходов. Результат совпадает с тем боем, что сохраняли, только если
    // вся случайность боя идёт через единственный mt19937 внутри движка.
    // DataError, если бой в этом месте уже закончился раньше, чем записано в файле.
    // Attach subscribers to the reconstructed armies, without historical
    // notifications. Undo starts at the loaded checkpoint.
    static BattleSession replay(const SaveData& data,
        const std::vector<std::shared_ptr<DamageObserver>>& observers = {});
};
