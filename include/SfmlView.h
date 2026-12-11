#pragma once
#include <filesystem>
#include <memory>
#include "View.h"

class SfmlView final : public View {
public:
    explicit SfmlView(const std::filesystem::path& assetDirectory);
    ~SfmlView() override;
    void setSessionHistory(bool undo, bool redo) override;
    void setPlaybackHandler(PlaybackHandler handler) override;
    std::optional<ArmyEdit> takeArmyEdit() override;
    std::optional<std::uint32_t> readSetupNumber(const std::string& prompt,
        std::uint32_t min, std::uint32_t max, NumberCancel cancel, std::uint32_t initial) override;
    void setStage(ViewStage stage) override;
    void setBattleProgress(int turn, BattleMode mode) override;
    void setTurnHistory(bool undo, bool redo) override;
    void rewindBattle(int turn) override;
    TurnAction waitForTurn(BattleMode mode) override;
    bool handoff(int team) override;
    void showRecruitment(const RecruitmentSnapshot& snapshot) override;
    void clearDisplay() override;
    std::optional<std::uint32_t> readNumberCancelable(const std::string& prompt,
        std::uint32_t min, std::uint32_t max, NumberCancel cancel) override;
    std::optional<std::string> readText(const std::string& prompt,
        std::size_t maxBytes) override;
    std::optional<std::uint32_t> readNumber(const std::string& prompt,
        std::uint32_t min, std::uint32_t max) override;
    std::optional<std::uint32_t> choose(const std::vector<MenuChoice>& choices) override;
    void message(const std::string& text) override;
    void battleMessage(int turn, int team, const std::string& text) override;
    void signalDeath() override;
    void battleEvent(const BattleEvent& event, const std::string& text) override;
    void presentBattleEvent(const BattleEvent& event, const std::string& text, bool visible,
                            const std::function<void()>& onImpact = {}) override;
    void finishBattleEvents() override;
    void showArmies(const BattleSnapshot& snapshot) override;
    void showResult(int winner, const std::string& text) override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
