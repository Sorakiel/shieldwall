#pragma once
#include <functional>
#include <random>
#include "Army.h"
#include "BattleEngine.h"
#include "BattleTurnHistory.h"
#include "UserInterface.h"

struct RunResult {
    bool finished;
    int turn;
    BattleMode mode;
    TurnAction action = TurnAction::Next;
};

class BattleRunner {
public:
    explicit BattleRunner(UserInterface& ui) : ui_(ui) {}
    RunResult run(BattleEngine& engine, Army& a, Army& b, std::mt19937& logRng,
                  BattleMode mode = BattleMode::Automatic, int turn = 0,
                  const std::function<void(int)>& onTurn = {},
                  const std::function<void(int)>& onSave = {},
                  BattleTurnHistory* history = nullptr, BattleSession* session = nullptr, SaveData* data = nullptr);

private:
    UserInterface& ui_;
};
