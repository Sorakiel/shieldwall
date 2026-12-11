#pragma once
#include <istream>
#include <ostream>
#include "View.h"

enum class ConsoleColorMode { Automatic, Never, Always };

class ConsoleView final : public View {
public:
    ConsoleView(std::istream& in, std::ostream& out,
        ConsoleColorMode colors = ConsoleColorMode::Automatic) : in_(in), out_(out), colors_(colors) {}
    void clearDisplay() override;
    void setTurnHistory(bool undo, bool redo) override { undoTurn_ = undo; redoTurn_ = redo; }
    void rewindBattle(int turn) override;
    void setSessionHistory(bool undo, bool redo) override { sessionUndo_ = undo; sessionRedo_ = redo; }
    std::optional<std::uint32_t> readNumberCancelable(const std::string& prompt,
        std::uint32_t min, std::uint32_t max, NumberCancel cancel) override;
    std::optional<std::string> readText(const std::string& prompt,
        std::size_t maxBytes) override;
    std::optional<std::uint32_t> readNumber(const std::string& prompt,
        std::uint32_t min, std::uint32_t max) override;
    std::optional<std::uint32_t> choose(const std::vector<MenuChoice>& choices) override;
    TurnAction waitForTurn(BattleMode mode) override;
    bool handoff(int team) override;
    void showRecruitment(const RecruitmentSnapshot& snapshot) override;
    void message(const std::string& text) override;
    void battleMessage(int turn, int team, const std::string& text) override;
    void signalDeath() override;
    void showArmies(const BattleSnapshot& snapshot) override;

private:
    std::istream& in_;
    std::ostream& out_;
    ConsoleColorMode colors_;
    bool colorsEnabled() const;
    bool beginTeamColor(int team);
    bool lastLineBlank_ = true;
    int logTurn_ = -1;
    bool undoTurn_ = false, redoTurn_ = false;
    struct JournalEntry { int turn, team; std::string text; };
    std::vector<JournalEntry> journal_;
    void printEntry(const JournalEntry& entry);
    bool sessionUndo_ = false, sessionRedo_ = false;
    void navigationHint();
    void checkNavigation(const std::string& line) const;
    void separateBlock();
};
