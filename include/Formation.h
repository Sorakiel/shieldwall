#pragma once
#include <algorithm>
#include <cstddef>

enum class Formation { Column, Triple, Wall };

// Места заполняются слева направо, начиная с переднего ряда.
class FormationStrategy {
public:
    virtual ~FormationStrategy() = default;
    virtual std::size_t width(std::size_t soldiers) const = 0;

    std::size_t distance(std::size_t a, std::size_t b, std::size_t soldiers) const {
        const auto w = width(soldiers);
        const auto delta = [](auto x, auto y) { return x < y ? y - x : x - y; };
        return delta(a / w, b / w) + delta(a % w, b % w);
    }

    static const FormationStrategy& forKind(Formation kind);
};

inline const FormationStrategy& FormationStrategy::forKind(Formation kind) {
    struct Column final : FormationStrategy {
        std::size_t width(std::size_t) const override { return 1; }
    };
    struct Triple final : FormationStrategy {
        std::size_t width(std::size_t) const override { return 3; }
    };
    struct Wall final : FormationStrategy {
        std::size_t width(std::size_t n) const override { return std::max<std::size_t>(1, n); }
    };
    static const Column column;
    static const Triple triple;
    static const Wall wall;
    switch (kind) {
    case Formation::Triple: return triple;
    case Formation::Wall: return wall;
    default: return column;
    }
}
