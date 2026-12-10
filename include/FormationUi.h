#pragma once
#include "Formation.h"
#include <array>
#include <cstdint>

namespace formationui {
struct Option {
    Formation kind;
    std::uint32_t action;
    const char* name;
};
inline constexpr std::array<Option, 3> Options{{
    {Formation::Column, 50, "Колонна по одному"},
    {Formation::Triple, 51, "Колонна по три"},
    {Formation::Wall, 52, "Стенка на стенку"}
}};
inline const char* name(Formation kind) {
    for (const auto& option : Options)
        if (option.kind == kind) return option.name;
    return "";
}

// The front rank faces the enemy. Wall formations scroll along the front,
// while both kinds of columns scroll through successive ranks.
struct Grid {
    Formation kind;
    std::size_t count;
    std::size_t width() const { return FormationStrategy::forKind(kind).width(count); }
    std::size_t rank(std::size_t i) const { return kind == Formation::Wall ? 0 : i / width(); }
    std::size_t lane(std::size_t i) const { return kind == Formation::Wall ? i : i % width(); }
    std::size_t scrollIndex(std::size_t i) const { return kind == Formation::Wall ? lane(i) : rank(i); }
    std::size_t length() const { return count ? scrollIndex(count - 1) + 1 : 0; }
    std::size_t visible() const { return kind == Formation::Wall ? 3 : 5; }
};
} // namespace formationui
