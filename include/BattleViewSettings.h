#pragma once

struct BattleViewSettings {
    bool hitLog = false;
    bool deathAlert = false;
    float speed = 1.f;
    bool paused = false;

    bool operator==(const BattleViewSettings& other) const {
        return hitLog == other.hitLog && deathAlert == other.deathAlert &&
               speed == other.speed && paused == other.paused;
    }
};
