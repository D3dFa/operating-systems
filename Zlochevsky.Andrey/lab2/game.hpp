#pragma once

#include <cstdlib>

struct Round {
    bool hidden;
    bool caught;
    bool revived;
    bool alive;
};

inline Round resolveRound(int wolf, int kid, bool wasAlive) {
    // Variant 1 has one kid, so 70/n and 20/n are 70 and 20.
    const int difference = std::abs(wolf - kid);
    const bool hidden = wasAlive && difference <= 70;
    const bool caught = wasAlive && !hidden;
    const bool revived = !wasAlive && difference <= 20;
    return {hidden, caught, revived, hidden || revived};
}
