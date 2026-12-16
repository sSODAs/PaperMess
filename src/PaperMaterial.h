#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "PaperRotation.h"

namespace PaperMaterial
{
    constexpr double TEXTURE_STRENGTH = 1.2;
    constexpr double EDGE_DARKNESS = 3.0;

    constexpr double SHADOW_OFFSET_X = 3.0;
    constexpr double SHADOW_OFFSET_Y = 5.0;
    constexpr double SHADOW_RADIUS = 10.0;
    constexpr double SHADOW_OPACITY = 0.12;

    inline double SmoothStep(
        double a,
        double b,
        double value)
    {
        double t = std::clamp(
            (value - a) / (b - a),
            0.0, 1.0
        );

        return t * t * (3.0 - 2.0 * t);
    }

    inline double Noise(int x, int y)
    {
        uint32_t n =
            static_cast<uint32_t>(x) * 374761393u +
            static_cast<uint32_t>(y) * 668265263u;

        n = (n ^ (n >> 13)) * 1274126177u;
        n ^= n >> 16;

        return (n & 65535u) / 65535.0;
    }

    inline uint32_t SurfacePixel(
        uint32_t base,
        int x,
        int y,
        int width,
        int height,
        int margin)
    {
        if (x < margin ||
            y < margin ||
            x >= width - margin ||
            y >= height - margin)
            return 0;

        int localX = x - margin;
        int localY = y - margin;

        int paperW = width - margin * 2;
        int paperH = height - margin * 2;

        double v =
            static_cast<double>(localY) /
            std::max(1, paperH - 1);

        // Very light top variation, not a strong adhesive strip.
        double topLight =
            1.0 * (1.0 - SmoothStep(0.0, 0.15, v));

        double lighting =
            1.2 * (1.0 - v) +
            0.6 * std::sin(v * PAPER_PI * 0.5);

        double grain =
            (Noise(localX, localY) * 2.0 - 1.0)
            * TEXTURE_STRENGTH;

        double edge = 0.0;

        if (localX == paperW - 1 ||
            localY == paperH - 1)
        {
            edge = -EDGE_DARKNESS;
        }
        else if (localX == 0 ||
                 localY == 0)
        {
            edge = 1.8;
        }

        double shade =
            topLight + lighting + grain + edge;

        auto channel = [shade](uint32_t c)
        {
            return static_cast<uint32_t>(
                std::lround(
                    std::clamp(
                        c + shade,
                        0.0,
                        255.0
                    )
                )
            );
        };

        uint32_t r = channel((base >> 16) & 255u);
        uint32_t g = channel((base >> 8) & 255u);
        uint32_t b = channel(base & 255u);

        return 0xFF000000u |
               (r << 16) |
               (g << 8) |
               b;
    }

    inline double BoxDistance(
        double x,
        double y,
        double halfWidth,
        double halfHeight)
    {
        double dx = std::abs(x) - halfWidth;
        double dy = std::abs(y) - halfHeight;

        return std::hypot(
            std::max(dx, 0.0),
            std::max(dy, 0.0)
        ) + std::min(
            std::max(dx, dy),
            0.0
        );
    }

    inline bool RenderShadow(
        HWND hwnd,
        HDC screenDC,
        int width,
        int height,
        int margin,
        double angle)
    {
        if (!hwnd)
            return false;

        constexpr int N = PAPER_CANVAS;

        std::vector<uint32_t> pixels(N * N, 0u);

        const double center = (N - 1) * 0.5;

        const double halfW =
            (width - margin * 2) * 0.5;

        const double halfH =
            (height - margin * 2) * 0.5;

        const double c = std::cos(angle);
        const double s = std::sin(angle);

        for (int y = 0; y < N; ++y)
        {
            for (int x = 0; x < N; ++x)
            {
                double dx =
                    x - center - SHADOW_OFFSET_X;

                double dy =
                    y - center - SHADOW_OFFSET_Y;

                double u = c * dx + s * dy;
                double v = -s * dx + c * dy;

                double distance = BoxDistance(
                    u, v, halfW, halfH
                );

                double shadow =
                    1.0 - SmoothStep(
                        0.0,
                        SHADOW_RADIUS,
                        distance
                    );

                double depth = std::clamp(
                    (v + halfH) / (2.0 * halfH),
                    0.0, 1.0
                );

                double opacity =
                    SHADOW_OPACITY *
                    (0.75 + 0.25 * depth);

                double alpha = shadow * opacity;

                uint32_t a =
                    static_cast<uint32_t>(
                        std::lround(
                            std::clamp(
                                alpha,
                                0.0, 1.0
                            ) * 255.0
                        )
                    );

                pixels[y * N + x] = a << 24;
            }
        }

        return PaperRotation::Present(
            hwnd,
            screenDC,
            pixels.data(),
            N,
            N,
            0.0
        );
    }
}
