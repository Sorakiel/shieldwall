#include "ConsoleUI.h"
#include "ConsoleView.h"
#include "EventFormatter.h"
#include "CloneIdentity.h"
#include "CloneEventData.h"
#include "Mage.h"
#include <utility>
#include <unordered_set>

ConsoleUI::ConsoleUI(std::istream& in, std::ostream& out)
    : ownedView_(std::make_unique<ConsoleView>(in, out)), view_(ownedView_.get()) {
}

void ConsoleUI::setPlaybackHandler(PlaybackHandler handler) { view_->setPlaybackHandler(std::move(handler)); }
std::optional<ArmyEdit> ConsoleUI::takeArmyEdit() { return view_->takeArmyEdit(); }
std::optional<std::uint32_t> ConsoleUI::readSetupNumber(const std::string& prompt,
    std::uint32_t min, std::uint32_t max, NumberCancel cancel, std::uint32_t initial) {
    return view_->readSetupNumber(prompt, min, max, cancel, initial);
}

void ConsoleUI::setStage(ViewStage stage) {
    if (stage == ViewStage::MainMenu) {
        cloneCounts_ = {};
        eventFrame_ = {};
        eventPlayback_.reset();
    }
    view_->setStage(stage);
}
void ConsoleUI::clearDisplay() { view_->clearDisplay(); }

std::optional<std::uint32_t> ConsoleUI::readNumberCancelable(const std::string& prompt,
    std::uint32_t min, std::uint32_t max, NumberCancel cancel) {
    return view_->readNumberCancelable(prompt, min, max, cancel);
}

void ConsoleUI::setBattleProgress(int turn, BattleMode mode) {
    view_->setBattleProgress(turn, mode);
}

TurnAction ConsoleUI::waitForTurn(BattleMode mode) { return view_->waitForTurn(mode); }
bool ConsoleUI::handoff(int team) { return view_->handoff(team); }

void ConsoleUI::showRecruitment(const RecruitmentSnapshot& snapshot) {
    view_->showRecruitment(snapshot);
}

std::optional<std::uint32_t> ConsoleUI::choose(const std::vector<MenuChoice>& choices) {
    return view_->choose(choices);
}

std::optional<std::uint32_t> ConsoleUI::readNumber(const std::string& prompt,
    std::uint32_t min, std::uint32_t max) {
    return view_->readNumber(prompt, min, max);
}

std::optional<std::string> ConsoleUI::readText(const std::string& prompt, std::size_t maxBytes) {
    return view_->readText(prompt, maxBytes);
}

void ConsoleUI::message(const std::string& text) { view_->message(text); }

void ConsoleUI::showArmies(Army& a, Army& b) {
    BattleSnapshot snapshot;
    Army* armies[] = { &a, &b };
    for (int team = 0; team < 2; ++team) {
        auto& output = snapshot.armies[team];
        Army& army = *armies[team];
        observers_[team].clear();
        // Army-wide observers also follow units inserted during the current turn.
        army.subscribeDamage(observers_[team].journal);
        army.subscribeDamage(observers_[team].alert);
        output.name = EventFormatter::teamName(team);
        output.totalCost = army.totalCost();
        output.formation = army.formation();
        output.units.reserve(army.size());
        for (std::size_t i = 0; i < army.size(); ++i) {
            Unit& unit = *army.at(i);
            const auto* archer = dynamic_cast<const Archer*>(&unit);
            output.clonesCreated = std::max(output.clonesCreated, cloneidentity::parse(unit.name()).number);
            const auto* mage = dynamic_cast<const Mage*>(&unit);
            if (mage) output.clonesCreated = std::max(output.clonesCreated, mage->clonesCreated());
            output.units.push_back({unit.kind(), unit.name(), unit.hp(), unit.maxHp(), unit.cost(),
                                    unit.meleeAttack(), unit.defense(), archer ? archer->rangedAttack() : 0,
                                    true, mage ? mage->range() : archer ? archer->range() : 0});
        }
    }
    for (int team = 0; team < 2; ++team) cloneCounts_[team] = snapshot.armies[team].clonesCreated;
    snapshot.finished = a.isDefeated() || b.isDefeated();
    eventFrame_ = snapshot;
    eventPlayback_.reset();
    // Копии остаются валидными после removeDead() на следующем ходе.
    view_->showArmies(snapshot);
}

void ConsoleUI::presentObservedHit(const BattleEvent& event, bool newClone) {
    auto logHit = [&](int team, std::string text) {
        turnJournal_.push_back({event.turn, team, std::move(text)});
        restoreJournalEntry(turnJournal_.back());
    };
    if ((event.type != EventType::Melee && event.type != EventType::Shot) ||
        (event.team != 0 && event.team != 1)) return;
    const int team = 1 - event.team;
    auto& observers = observers_[team];
    auto& hits = observers.journal->hits;
    const bool observed = !hits.empty() && hits.front().name == event.target && hits.front().after == event.hpLeft;
    if (observed) {
        const auto hit = std::move(hits.front());
        hits.pop_front();
        if (view_->battleSettings().hitLog) {
            logHit(team, "Удар по «" + hit.name + "»: сила " +
                std::to_string(hit.incoming) + ", здоровье " + std::to_string(hit.before) +
                " → " + std::to_string(hit.after) + ".");
        }
    } else if (newClone && view_->battleSettings().hitLog) {
        // A clone can be shot inside nextTurn(), before the UI sees it to subscribe.
        // The event records actual HP loss, including overkill clamping, but not raw attack power.
        logHit(team, "Удар по «" + event.target + "»: урон " +
            std::to_string(event.damage) + ", здоровье " + std::to_string(event.hpLeft + event.damage) +
            " → " + std::to_string(event.hpLeft) + ".");
    }
    auto& deaths = observers.alert->victims;
    if (event.hpLeft == 0 && !deaths.empty() && deaths.front() == event.target) {
        deaths.pop_front();
        if (view_->battleSettings().deathAlert) view_->signalDeath();
    } else if (newClone && !observed && event.hpLeft == 0 && event.damage > 0 &&
               view_->battleSettings().deathAlert) {
        view_->signalDeath();
    }
}

void ConsoleUI::showEvents(const std::vector<BattleEvent>& events, std::mt19937& rng) {
    turnJournal_.clear();
    std::array<std::unordered_set<std::string>, 2> newClones;
    for (const BattleEvent& event : events) {
        std::string cloneName;
        if (event.type == EventType::Clone && event.team >= 0 && event.team < 2) {
            const auto data = presentation::cloneData(event);
            auto& number = cloneCounts_[static_cast<std::size_t>(event.team)];
            ++number;
            cloneName = data.name.empty() ? cloneidentity::numbered(event.target, number) : data.name;
            number = std::max(number, cloneidentity::parse(cloneName).number);
            newClones[event.team].insert(cloneName);
        }
        // Formatting every event preserves the separate journal RNG sequence.
        const auto step = eventPlayback_.begin(eventFrame_, event);
        eventPlayback_.commit(eventFrame_, step);
        const auto text = EventFormatter::format(event, rng, false, cloneName);
        if (step.visible) turnJournal_.push_back({event.turn, event.team, text});
        if ((event.type == EventType::Shot || event.type == EventType::Melee) &&
            (event.team == 0 || event.team == 1)) {
            const bool newClone = newClones[1 - event.team].count(event.target) != 0;
            view_->presentBattleEvent(event, text, step.visible, [&] { presentObservedHit(event, newClone); });
        } else {
            view_->presentBattleEvent(event, text, step.visible);
        }
    }
    view_->finishBattleEvents();
}

void ConsoleUI::showResult(int winner) {
    const std::string text = winner == 0 || winner == 1
        ? std::string("Итог: победили ") + EventFormatter::teamName(winner) + "."
        : winner == -2 ? "Итог: ничья." : "Итог: победитель не определён.";
    view_->showResult(winner, text);
}
