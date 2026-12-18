#pragma once
#include <algorithm>
#include <cmath>

namespace PaperInteraction
{
    enum class Grip
    {
        Outside,
        Move,
        ResizeLeft,
        ResizeRight,
        ResizeTop,
        ResizeTopLeft,
        ResizeTopRight,
        ResizeBottomLeft,
        ResizeBottomRight
    };
    inline Grip Classify(double x, double y, int width, int height, int margin)
    {
        const double left = margin - .5, right = width - margin - .5;
        const double top = margin - .5, bottom = height - margin - .5;
        const double w = right - left, h = bottom - top;
        if (w <= 0. || h <= 0. || x < left - 1. || x > right + 1. || y < top - 1. || y > bottom + 1.)
            return Grip::Outside;
        const double edge = std::min(10., std::min(w, h) * .10);
        const double corner = std::min(18., std::min(w, h) * .15);
        // Corners take priority; bottom edge alone remains a move zone.
        if (y <= top + corner && x <= left + corner)
            return Grip::ResizeTopLeft;
        if (y <= top + corner && x >= right - corner)
            return Grip::ResizeTopRight;
        if (y >= bottom - corner && x <= left + corner)
            return Grip::ResizeBottomLeft;
        if (y >= bottom - corner && x >= right - corner)
            return Grip::ResizeBottomRight;
        if (y <= top + edge)
            return Grip::ResizeTop;
        if (x <= left + edge)
            return Grip::ResizeLeft;
        if (x >= right - edge)
            return Grip::ResizeRight;
        return Grip::Move;
    }
    inline bool IsResize(Grip g)
    {
        return g != Grip::Outside && g != Grip::Move;
    }
    struct Delta
    {
        double width, height;
    };
    inline Delta ResizeDelta(Grip grip, double x, double y)
    {
        switch (grip)
        {
        case Grip::ResizeLeft:
            return {-2. * x, 0.};
        case Grip::ResizeRight:
            return {2. * x, 0.};
        case Grip::ResizeTop:
            return {0., -2. * y};
        case Grip::ResizeTopLeft:
            return {-2. * x, -2. * y};
        case Grip::ResizeTopRight:
            return {2. * x, -2. * y};
        case Grip::ResizeBottomLeft:
            return {-2. * x, 2. * y};
        case Grip::ResizeBottomRight:
            return {2. * x, 2. * y};
        default:
            return {0., 0.};
        }
    }
    inline int CursorAxis(Grip grip, double rotation)
    {
        constexpr double pi = 3.14159265358979323846;
        double a = rotation;
        switch (grip)
        {
        case Grip::ResizeTop:
            a += pi * .5;
            break;
        case Grip::ResizeTopLeft:
        case Grip::ResizeBottomRight:
            a += pi * .25;
            break;
        case Grip::ResizeTopRight:
        case Grip::ResizeBottomLeft:
            a -= pi * .25;
            break;
        default:
            break;
        }
        int i = static_cast<int>(std::lround(std::remainder(a, pi) / (pi * .25)));
        return (i % 4 + 4) % 4;
    }
    struct Motion
    {
        double speed = 0.;
        void Reset() { speed = 0.; }
        double Sample(double dx, double dy, double elapsed)
        {
            const double distance = std::hypot(dx, dy);
            if (!std::isfinite(distance) || !std::isfinite(elapsed))
            {
                Reset();
                return 0.;
            }
            if (elapsed > .15)
                Reset();
            const double dt = std::clamp(elapsed, .004, .10);
            const double measured = std::min(2400., distance / dt);
            speed += (measured - speed) * (1. - std::exp(-dt / .045));
            const double gain = .30 + 1.05 * std::clamp(speed / 900., 0., 1.);
            return std::clamp(distance * gain, 0., 45.);
        }
    };
} // namespace PaperInteraction
