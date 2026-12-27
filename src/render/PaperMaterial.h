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
            0.0, 1.0);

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

    // Lighting that depends only on the row, shared by the per-pixel and
    // per-row shading paths.
    inline double RowLight(int localY, int paperH)
    {
        double v =
            static_cast<double>(localY) /
            std::max(1, paperH - 1);

        double topLight =
            1.0 * (1.0 - SmoothStep(0.0, 0.15, v));

        double lighting =
            1.2 * (1.0 - v) +
            0.6 * std::sin(v * PAPER_PI * 0.5);

        return topLight + lighting;
    }

    inline uint32_t ShadePixel(
        uint32_t base,
        int localX,
        int localY,
        int paperW,
        int paperH,
        double rowLight)
    {
        double grain =
            (Noise(localX, localY) * 2.0 - 1.0) * TEXTURE_STRENGTH;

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
            rowLight + grain + edge;

        auto channel = [shade](uint32_t c)
        {
            // Value is clamped to >= 0, so +0.5 and truncate rounds like lround.
            return static_cast<uint32_t>(
                std::clamp(
                    c + shade,
                    0.0,
                    255.0) +
                0.5);
        };

        uint32_t r = channel((base >> 16) & 255u);
        uint32_t g = channel((base >> 8) & 255u);
        uint32_t b = channel(base & 255u);

        return 0xFF000000u |
               (r << 16) |
               (g << 8) |
               b;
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

        const int localY = y - margin;
        const int paperW = width - margin * 2;
        const int paperH = height - margin * 2;
        return ShadePixel(base, x - margin, localY, paperW, paperH, RowLight(localY, paperH));
    }

    // Same pixels as SurfacePixel for a whole row, computing the row's sin and
    // smoothstep once instead of once per pixel.
    inline void SurfaceRow(
        uint32_t base,
        uint32_t *out,
        int y,
        int width,
        int height,
        int margin)
    {
        const int paperW = width - margin * 2;
        const int paperH = height - margin * 2;
        const int localY = y - margin;
        if (localY < 0 || localY >= paperH || paperW <= 0)
        {
            std::fill(out, out + width, 0u);
            return;
        }
        const double rowLight = RowLight(localY, paperH);
        std::fill(out, out + margin, 0u);
        // Interior pixels add the same offset to all three integer channels.
        // Round once and use the pre-clamped colour. Edges retain their own light.
        if (localY == 0 || localY == paperH - 1 || paperW < 2)
        {
            for (int x = 0; x < paperW; ++x)
                out[margin + x] = ShadePixel(base, x, localY, paperW, paperH, rowLight);
        }
        else
        {
            uint32_t shades[9]{};
            for (int i = 0; i < 9; ++i)
            {
                auto channel = [&](int shift)
                {
                    return uint32_t(std::clamp(int((base >> shift) & 255u) + i - 4, 0, 255)) << shift;
                };
                shades[i] = 0xff000000u | channel(16) | channel(8) | channel(0);
            }
            out[margin] = ShadePixel(base, 0, localY, paperW, paperH, rowLight);
            for (int x = 1; x < paperW - 1; ++x)
            {
                const double grain = (Noise(x, localY) * 2.0 - 1.0) * TEXTURE_STRENGTH;
                out[margin + x] = shades[std::clamp(int(rowLight + grain + 4.5), 0, 8)];
            }
            out[margin + paperW - 1] = ShadePixel(base, paperW - 1, localY, paperW, paperH, rowLight);
        }
        std::fill(out + margin + paperW, out + width, 0u);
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
                   std::max(dy, 0.0)) +
               std::min(
                   std::max(dx, dy),
                   0.0);
    }

    inline bool RenderShadow(
        HWND hwnd,
        HDC screenDC,
        int width,
        int height,
        int margin,
        double angle,
        int canvas,
        POINT *destination)
    {
        if (!hwnd)
            return false;

        const int N = canvas;

        std::vector<uint32_t> pixels(N * N, 0u);

        const double center = (N - 1) * 0.5;
        const double halfW = (width - margin * 2) * 0.5;
        const double halfH = (height - margin * 2) * 0.5;

        const double c = std::cos(angle);
        const double s = std::sin(angle);

        for (int y = 0; y < N; ++y)
        {
            for (int x = 0; x < N; ++x)
            {
                double dx = x - center - SHADOW_OFFSET_X;
                double dy = y - center - SHADOW_OFFSET_Y;

                double u = c * dx + s * dy;
                double v = -s * dx + c * dy;

                double distance = BoxDistance(u, v, halfW, halfH);

                double shadow =
                    1.0 - SmoothStep(0.0, SHADOW_RADIUS, distance);

                double depth = std::clamp(
                    (v + halfH) / (2.0 * halfH),
                    0.0, 1.0);

                double opacity =
                    SHADOW_OPACITY *
                    (0.75 + 0.25 * depth);

                double alpha = shadow * opacity;

                uint32_t a =
                    static_cast<uint32_t>(
                        std::lround(
                            std::clamp(alpha, 0.0, 1.0) * 255.0));

                pixels[y * N + x] = a << 24;
            }
        }

        return PaperRotation::Present(
            hwnd,
            screenDC,
            pixels.data(),
            N,
            N,
            0.0,
            N,
            destination);
    }
}
