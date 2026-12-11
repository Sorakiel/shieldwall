#pragma once
#include <utility>
#include <vector>

// Each command keeps the alternative value. Swapping also restores
// the exact choice when redo follows undo.
template <class T> class SettingHistory {
public:
    T value{};

    bool execute(T next) {
        if (next == value) return false;
        commands_.resize(cursor_);
        commands_.push_back(std::move(next));
        std::swap(value, commands_[cursor_++]);
        return true;
    }
    bool canUndo() const { return cursor_ != 0; }
    bool canRedo() const { return cursor_ < commands_.size(); }
    bool undo() {
        if (!canUndo()) return false;
        std::swap(value, commands_[--cursor_]);
        return true;
    }
    bool redo() {
        if (!canRedo()) return false;
        std::swap(value, commands_[cursor_++]);
        return true;
    }

private:
    std::vector<T> commands_;
    std::size_t cursor_ = 0;
};
