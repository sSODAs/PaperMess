#pragma once
#include "PaperBending.h"

// Quasi-static adhesion: a straight peel front advances across the three
// adhesive rows. The existing angular XPBD solver deforms the released rows.
namespace PaperPeel
{
    enum class Stage
    {
        Attached,
        Peeling,
        Detached,
        Reattaching
    };
    constexpr double PULL_FRACTION = .16;
    constexpr double MIN_PULL_PX = 22.;
    constexpr double MAX_PULL_PX = 48.;
    inline double PullThreshold(double height)
    {
        return std::clamp(height * PULL_FRACTION, MIN_PULL_PX, MAX_PULL_PX);
    }
    constexpr double LIFT_PX = 44.;
    constexpr double LIFT_RATE = 14.;
    struct State
    {
        Stage stage = Stage::Attached;
        double progress = 0.;
        double savedRest = 0.;
    };
    inline bool Holding(const State &p)
    {
        return p.stage == Stage::Peeling || p.stage == Stage::Detached;
    }
    inline bool Begin(State &p, PaperBending::State &b)
    {
        if (p.stage != Stage::Attached)
            return false;
        p.savedRest = b.rest;
        p.progress = 0.;
        p.stage = Stage::Peeling;
        return true;
    }
    // Return true only on the transition to fully detached.
    inline bool Pull(State &p, PaperBending::State &b, double localPull, double height)
    {
        if (p.stage != Stage::Peeling)
            return false;
        const double threshold = PullThreshold(height);
        const double next = std::max(p.progress, std::clamp(localPull / threshold, 0., 1.));
        if (next <= p.progress)
            return false;
        const double delta = next - p.progress;
        p.progress = next;
        const int released = std::min(PaperBending::PIN_ROWS,
                                      static_cast<int>(std::floor(next * PaperBending::PIN_ROWS + 1e-9)));
        b.pinRows = PaperBending::PIN_ROWS - released;
        b.rest = std::max(p.savedRest, PaperBending::MAX_ANGLE * std::sqrt(next));
        // Give immediate feedback, then let XPBD settle towards the held shape.
        // Only released segments may move; the adhesive remains flat.
        for (int i = b.pinRows; i < PaperBending::ROWS; ++i)
        {
            const double target = PaperBending::RestAngle(i, b.rest, b.pinRows);
            const double change = std::clamp(target - b.angle[i], 0., .18);
            b.angle[i] += change;
        }
        PaperBending::Impulse(b, delta * threshold);
        b.active = true;
        if (next >= 1.)
        {
            b.pinRows = 0;
            b.rest = .38;
            p.stage = Stage::Detached;
            return true;
        }
        return false;
    }
    inline void Release(State &p, PaperBending::State &b)
    {
        if (!Holding(p))
            return;
        if (p.progress == 0.)
        {
            p = State{};
            return;
        }
        p.stage = Stage::Reattaching;
        // Flatten first, then re-pin. This avoids snapping a bent row to the screen.
        b.rest = 0.;
        b.active = true;
    }
    inline void Cancel(State &p, PaperBending::State &b)
    {
        if (p.stage != Stage::Attached)
            b.rest = p.savedRest;
        b.pinRows = PaperBending::PIN_ROWS;
        b.lift = 0.;
        PaperBending::Snap(b);
        p = State{};
    }
    inline bool NeedsTick(const State &p, const PaperBending::State &b)
    {
        return b.active || p.stage == Stage::Reattaching ||
               (p.stage == Stage::Detached && b.lift < LIFT_PX);
    }
    inline void Advance(State &p, PaperBending::State &b, double elapsed)
    {
        const double dt = std::clamp(elapsed, 0., .1);
        const double target = p.stage == Stage::Detached ? LIFT_PX : 0.;
        b.lift += (target - b.lift) * (1. - std::exp(-LIFT_RATE * dt));
        if (std::abs(target - b.lift) < .04)
            b.lift = target;
        PaperBending::Advance(b, dt);
        if (p.stage == Stage::Reattaching && !b.active && b.lift == 0.)
        {
            b.pinRows = PaperBending::PIN_ROWS;
            b.rest = p.savedRest;
            // All angles are flat now. Restore the original rest shape smoothly.
            b.active = b.rest > 0.;
            p = State{};
        }
    }
}
