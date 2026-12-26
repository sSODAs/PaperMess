#pragma once
#include <algorithm>
#include <array>
#include <cmath>

// Reduced-order XPBD: angular DOFs shared by each mesh row.
// Segment lengths are hard constraints by construction; no stretching.
namespace PaperBending
{
    constexpr int ROWS = 16;
    constexpr int PIN_ROWS = 3;
    constexpr double MAX_ANGLE = 0.8;
    constexpr double STYLE_TWO = 0.45;
    constexpr double DT = 1.0 / 120.0;
    constexpr double DAMPING = 6.0;
    constexpr double REST_COMPLIANCE = 1.0 / 130.0;
    constexpr double BEND_COMPLIANCE = 1.0 / 340.0;
    constexpr int ITERATIONS = 6;
    struct State
    {
        std::array<double, ROWS> angle{}, velocity{};
        double rest = 0.0;
        int pinRows = PIN_ROWS; // released rows remain free until reattachment
        double lift = 0.0;      // screen-space depth in pixels (orthographic projection)
        double accumulator = 0.0;
        bool active = false;
    };
    struct Row
    {
        double y, z, theta;
    };
    using Profile = std::array<Row, ROWS + 1>;
    inline double RestAngle(int i, double rest, int pins = PIN_ROWS)
    {
        return i < pins ? 0.0 : rest * (i - pins + 0.5) / (ROWS - pins);
    }
    inline void Snap(State &s)
    {
        for (int i = 0; i < ROWS; ++i)
            s.angle[i] = RestAngle(i, s.rest, s.pinRows);
        s.velocity.fill(0.0);
        s.accumulator = 0;
        s.active = false;
    }
    inline void Cycle(State &s)
    {
        s.rest = s.rest < .1 ? STYLE_TWO : s.rest < .6 ? MAX_ANGLE
                                                 : 0.;
        s.active = true;
    }
    inline void Impulse(State &s, double distance)
    {
        const double strength = std::clamp(distance * .012, 0., .6);
        if (strength < .002)
            return;
        for (int i = s.pinRows; i < ROWS; ++i)
        {
            const double t = double(i - s.pinRows + 1) / (ROWS - s.pinRows);
            s.velocity[i] = std::clamp(s.velocity[i] + strength * t * t, -4., 4.);
        }
        s.active = true;
    }
    inline void Step(State &s)
    {
        const auto old = s.angle;
        const double decay = std::exp(-DAMPING * DT);
        for (int i = s.pinRows; i < ROWS; ++i)
            s.angle[i] += s.velocity[i] * decay * DT;
        std::array<double, ROWS> lr{}, lb{};
        const double ar = REST_COMPLIANCE / (DT * DT), ab = BEND_COMPLIANCE / (DT * DT);
        for (int it = 0; it < ITERATIONS; ++it)
        {
            for (int i = s.pinRows; i < ROWS; ++i)
            {
                const double c = s.angle[i] - RestAngle(i, s.rest, s.pinRows);
                const double dl = (-c - ar * lr[i]) / (1. + ar);
                s.angle[i] += dl;
                lr[i] += dl;
            }
            for (int i = s.pinRows; i < ROWS; ++i)
            {
                const double wprev = i == s.pinRows ? 0. : 1.;
                const double desired = RestAngle(i, s.rest, s.pinRows) - RestAngle(i - 1, s.rest, s.pinRows);
                const double prev = i > 0 ? s.angle[i - 1] : 0.;
                const double c = s.angle[i] - prev - desired;
                const double dl = (-c - ab * lb[i]) / (1. + wprev + ab);
                s.angle[i] += dl;
                if (wprev > 0.)
                    s.angle[i - 1] -= wprev * dl;
                lb[i] += dl;
            }
            // One-sided contact and no overhang: projected mesh remains invertible.
            for (int i = s.pinRows; i < ROWS; ++i)
                s.angle[i] = std::clamp(s.angle[i], 0., MAX_ANGLE);
        }
        for (int i = s.pinRows; i < ROWS; ++i)
            s.velocity[i] = (s.angle[i] - old[i]) / DT;
    }
    inline void Advance(State &s, double elapsed)
    {
        if (!s.active)
            return;
        s.accumulator += std::clamp(elapsed, 0., .1);
        // Round to the nearest whole step instead of truncating. A 60 Hz frame is
        // exactly two steps, so truncation turned every small timing jitter into
        // alternating 1 and 3 step frames. The remainder stays within half a step.
        while (s.accumulator >= DT * .5)
        {
            Step(s);
            s.accumulator -= DT;
        }
        double error = 0., speed = 0.;
        for (int i = s.pinRows; i < ROWS; ++i)
        {
            error = std::max(error, std::abs(s.angle[i] - RestAngle(i, s.rest, s.pinRows)));
            speed = std::max(speed, std::abs(s.velocity[i]));
        }
        if (error < .001 && speed < .012)
            Snap(s);
    }
    inline bool Curved(const State &s)
    {
        if (s.lift > 1e-7)
            return true;
        for (double a : s.angle)
            if (a > 1e-7)
                return true;
        return false;
    }
    inline Profile BuildProfile(int height, int margin, const State &s)
    {
        const double step = (height - 2.0 * margin) / ROWS;
        Profile p{};
        p[0] = {margin - .5, s.lift, s.pinRows == 0 ? s.angle[0] : 0.};
        for (int i = 0; i < ROWS; ++i)
        {
            const double a = s.angle[i];
            p[i + 1] = {p[i].y + step * std::cos(a), p[i].z + step * std::sin(a),
                        i + 1 == ROWS ? a : (a + s.angle[i + 1]) * .5};
        }
        // Normals throughout the adhesive band are flat, including its boundary.
        if (s.pinRows > 0)
            p[s.pinRows].theta = 0.;
        return p;
    }
    inline double UnprojectY(double y, int height, int margin, const State &s)
    {
        const auto p = BuildProfile(height, margin, s);
        const double top = margin - .5, step = (height - 2.0 * margin) / ROWS;
        for (int j = 0; j < ROWS; ++j)
        {
            if (y <= p[j + 1].y || j == ROWS - 1)
                return top + step * (j + (y - p[j].y) / (p[j + 1].y - p[j].y));
        }
        return y;
    }
}
