#pragma once
#include <cstdint>
#include <istream>
#include <memory>
#include <optional>
#include <ostream>
#include <random>
#include <string>
#include <vector>
#include "Army.h"
#include "Event.h"
#include "UserInterface.h"
#include "BattlePlayback.h"
#include "BattleObservers.h"

class ConsoleUI final : public UserInterface {
public:
    ConsoleUI(std::istream& in, std::ostream& out);
    explicit ConsoleUI(View& view) : view_(&view) {}
    void setSessionHistory(bool undo, bool redo) override { view_->setSessionHistory(undo, redo); }

    void setPlaybackHandler(PlaybackHandler handler) override;
    std::optional<ArmyEdit> takeArmyEdit() override;
    std::optional<std::uint32_t> readSetupNumber(const std::string& prompt,
        std::uint32_t min, std::uint32_t max, NumberCancel cancel, std::uint32_t initial) override;
    void setStage(ViewStage stage) override;
    void setBattleProgress(int turn, BattleMode mode) override;
    void setTurnHistory(bool undo, bool redo) override { view_->setTurnHistory(undo, redo); }
    void rewindBattle(int turn) override { view_->rewindBattle(turn); }
    std::vector<BattleJournalEntry> takeTurnJournal() override { return std::move(turnJournal_); }
    void restoreJournalEntry(const BattleJournalEntry& entry) override {
        view_->battleMessage(entry.turn, entry.team, entry.text);
    }
    TurnAction waitForTurn(BattleMode mode) override;
    bool handoff(int team) override;
    void showRecruitment(const RecruitmentSnapshot& snapshot) override;
    std::optional<std::uint32_t> choose(const std::vector<MenuChoice>& choices) override;

    void clearDisplay() override;
    std::optional<std::uint32_t> readNumberCancelable(const std::string& prompt,
        std::uint32_t min, std::uint32_t max, NumberCancel cancel) override;
    std::optional<std::string> readText(const std::string& prompt,
        std::size_t maxBytes) override;
    std::optional<std::uint32_t> readNumber(const std::string& prompt, std::uint32_t min,
                                          std::uint32_t max) override;
    void message(const std::string& text) override;
    void showArmies(Army& a, Army& b) override;
    void showEvents(const std::vector<BattleEvent>& events, std::mt19937& rng) override;
    void showResult(int winner) override;

private:
    std::unique_ptr<View> ownedView_;
    View* view_;
    std::array<std::size_t, 2> cloneCounts_{};
    BattleSnapshot eventFrame_;
    std::vector<BattleJournalEntry> turnJournal_;
    presentation::Playback eventPlayback_;
    std::array<TeamObservers, 2> observers_;
    void presentObservedHit(const BattleEvent& event, bool newClone);
};
