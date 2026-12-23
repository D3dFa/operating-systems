#pragma once

#include <cstdlib>
#include <stdexcept>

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

class Game {
public:
    bool alive() const { return alive_; }
    int deadRounds() const { return deadRounds_; }
    bool finished() const { return deadRounds_ == 2; }

    Round play(int wolf, int kid) {
        if (finished()) throw std::logic_error("game already finished");
        if (wolf < 1 || wolf > 100 || kid < 1 || kid > (alive_ ? 100 : 50)) {
            throw std::out_of_range("roll out of range");
        }
        const auto result = resolveRound(wolf, kid, alive_);
        alive_ = result.alive;
        deadRounds_ = alive_ ? 0 : deadRounds_ + 1;
        return result;
    }

private:
    bool alive_ = true;
    int deadRounds_ = 0;
};
