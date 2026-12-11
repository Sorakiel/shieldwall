#pragma once
#include <cstdint>
#include <random>
#include <vector>
#include "Army.h"
#include "BuffGiver.h"
#include "Event.h"

class BattleEngine {
public:
    // ВРЕМЕННО: ограничиваем бой 1000 полными ходами, чтобы лечение и
    // клонирование не зацикливали автобой. Заменить правилом определения ничьей.
    static constexpr int MaxTurns = 1000;

    BattleEngine(Army& a, Army& b, std::uint32_t seed);
    BattleEngine(const BattleEngine&) = delete;
    BattleEngine& operator=(const BattleEngine&) = delete;
    std::vector<BattleEvent> nextTurn();   // один полный ход, три фазы
    std::vector<BattleEvent> runToEnd();   // автобой: nextTurn в цикле
    bool finished() const;
    int  winner()   const;                 // 0/1 — победитель, -1 — бой идёт, -2 — ничья
    int currentTurn() const { return turn_; }
    bool canUndo() const { return cursor_ > 0; }
    bool canRedo() const { return cursor_ < history_.size(); }
    bool undoTurn();                      // доступно и после BattleEnd
    std::vector<BattleEvent> redoTurn();  // пусто, если повторять нечего
    void clearHistory() { history_.clear(); cursor_ = 0; }

    void subscribeDamage(const std::shared_ptr<DamageObserver>& observer);
    void unsubscribeDamage(const std::shared_ptr<DamageObserver>& observer);

private:
    struct State {
        Army::Snapshot a, b;
        std::mt19937 rng;
        BuffGiver buffsA, buffsB;
        int turn;
    };
    State capture() const;
    void restore(const State& state);
    std::vector<BattleEvent> performTurn();

    // Command + memento: only a command may invoke the mutating turn algorithm.
    class TurnCommand {
    public:
        explicit TurnCommand(BattleEngine& engine);
        std::vector<BattleEvent> execute();
        void undo();
        std::vector<BattleEvent> redo();
    private:
        BattleEngine& engine_;
        State before_;
    };

    Army& a_;
    Army& b_;
    std::mt19937 rng_;
    BuffGiver buffsA_;
    BuffGiver buffsB_;
    int turn_ = 0;
    std::vector<std::unique_ptr<TurnCommand>> history_;
    std::size_t cursor_ = 0;
};
