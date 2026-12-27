#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
#include "PaperMaterial.h"
#include "physics/PaperBending.h"

namespace PaperMesh
{
    constexpr int COLS = 1;
    constexpr int ROWS = PaperBending::ROWS;

    struct Vec2
    {
        double x, y;
    };
    struct Vertex
    {
        Vec2 screen, shadow;
        double u, v, z;
        std::array<double, 3> normal;
        double light;
    };
    struct Triangle
    {
        int a, b, c;
    };
    constexpr auto Topology()
    {
        std::array<Triangle, COLS * ROWS * 2> result{};
        int k = 0;
        for (int j = 0; j < ROWS; ++j)
            for (int i = 0; i < COLS; ++i)
            {
                const int a = j * (COLS + 1) + i, b = a + 1, d = a + COLS + 1, e = d + 1;
                result[k++] = {a, b, e};
                result[k++] = {a, e, d};
            }
        return result;
    }

    struct Mesh
    {
        std::array<Vertex, (COLS + 1) * (ROWS + 1)> vertices;
        static constexpr auto triangles = Topology();
    };

    inline Mesh Build(int width, int height, int margin, const PaperBending::State &bending,
                      double angle, int canvas)
    {
        Mesh mesh;
        const double cx = (width - 1) * 0.5, cy = (height - 1) * 0.5;
        const double center = (canvas - 1) * 0.5;
        const double c = std::cos(angle), s = std::sin(angle);
        // Fixed upper-left screen-space light, normalized to the flat surface.
        constexpr double lx = -0.35, ly = -0.45, lz = 0.821583836;
        const auto profile = PaperBending::BuildProfile(height, margin, bending);
        for (int j = 0; j <= ROWS; ++j)
        {
            const double v = margin - 0.5 + (height - 2.0 * margin) * j / ROWS;
            const auto &p = profile[j];
            const double ny = -std::sin(p.theta), nz = std::cos(p.theta);
            const double nxScreen = -s * ny, nyScreen = c * ny;
            const double dot = nxScreen * lx + nyScreen * ly + nz * lz;
            const double light = std::clamp(0.75 + 0.25 * std::max(0.0, dot) / lz,
                                            0.80, 1.10);
            for (int i = 0; i <= COLS; ++i)
            {
                const double u = margin - 0.5 + (width - 2.0 * margin) * i / COLS;
                const double x = u - cx, y = p.y - cy;
                Vec2 screen{center + c * x - s * y, center + s * x + c * y};
                Vec2 shadow{screen.x + PaperMaterial::SHADOW_OFFSET_X + p.z * 0.10 + bending.lift * 0.12,
                            screen.y + PaperMaterial::SHADOW_OFFSET_Y + p.z * 0.12 + bending.lift * 0.16};
                mesh.vertices[j * (COLS + 1) + i] = {screen, shadow, u, v, p.z, {nxScreen, nyScreen, nz}, light};
            }
        }
        return mesh;
    }

    inline double Cross(Vec2 a, Vec2 b, Vec2 c)
    {
        return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    }

    // Shared edges may be visited twice; sample slots are overwritten, never added.
    // This prevents dark seams and double coverage between triangles.
    template <class F>
    inline void RasterTriangle(Vec2 a, Vec2 b, Vec2 c, int canvas,
                               bool supersample, F &&visit)
    {
        const double area = Cross(a, b, c);
        if (std::abs(area) < 1e-10)
            return;
        const int x0 = std::max(0, static_cast<int>(std::floor(std::min({a.x, b.x, c.x}) - 0.25)));
        const int y0 = std::max(0, static_cast<int>(std::floor(std::min({a.y, b.y, c.y}) - 0.25)));
        const int x1 = std::min(canvas - 1, static_cast<int>(std::ceil(std::max({a.x, b.x, c.x}) + 0.25)));
        const int y1 = std::min(canvas - 1, static_cast<int>(std::ceil(std::max({a.y, b.y, c.y}) + 0.25)));
        const int count = supersample ? 4 : 1;
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
            {
                for (int k = 0; k < count; ++k)
                {
                    Vec2 p{double(x), double(y)};
                    if (supersample)
                    {
                        p.x += (k & 1) ? 0.25 : -0.25;
                        p.y += (k & 2) ? 0.25 : -0.25;
                    }
                    const double wa = Cross(b, c, p) / area;
                    const double wb = Cross(c, a, p) / area;
                    const double wc = 1.0 - wa - wb;
                    if (wa >= -1e-8 && wb >= -1e-8 && wc >= -1e-8)
                        visit(y * canvas + x, k, wa, wb, wc);
                }
            }
    }

    inline uint32_t Shade(uint32_t pixel, double light)
    {
        const uint32_t alpha = pixel >> 24;
        uint32_t result = alpha << 24;
        for (int shift = 0; shift < 24; shift += 8)
        {
            const double v = ((pixel >> shift) & 255u) * light;
            result |= static_cast<uint32_t>(std::lround(std::clamp(v, 0.0, double(alpha)))) << shift;
        }
        return result;
    }

    inline std::vector<uint32_t> RasterPaper(const Mesh &mesh, const uint32_t *source,
                                             int width, int height, int margin, int canvas, bool supersample = true)
    {
        const size_t n = static_cast<size_t>(canvas) * canvas;
        // During large-note animation use full-resolution single sampling. The
        // geometry and texture are unchanged; full 4x coverage returns at rest.
        if (!supersample) {
            std::vector<uint32_t> out(n,0u);
            for (const auto &t : mesh.triangles) {
                const auto &a=mesh.vertices[t.a], &b=mesh.vertices[t.b], &c=mesh.vertices[t.c];
                RasterTriangle(a.screen,b.screen,c.screen,canvas,false,[&](int index,int,double wa,double wb,double wc){
                    const double u=std::clamp(wa*a.u+wb*b.u+wc*c.u,double(margin),double(width-margin-1));
                    const double v=std::clamp(wa*a.v+wb*b.v+wc*c.v,double(margin),double(height-margin-1));
                    out[index]=Shade(PaperRotation::SampleBilinear(source,width,height,u,v),wa*a.light+wb*b.light+wc*c.light);
                });
            }
            return out;
        }
        std::vector<std::array<uint32_t, 4>> samples(n, {0u, 0u, 0u, 0u});
        for (const auto &t : mesh.triangles)
        {
            const auto &a = mesh.vertices[t.a];
            const auto &b = mesh.vertices[t.b];
            const auto &c = mesh.vertices[t.c];
            RasterTriangle(a.screen, b.screen, c.screen, canvas, true,
                           [&](int index, int k, double wa, double wb, double wc)
                           {
                               // Clamp to opaque paper texels; silhouette AA comes from coverage.
                               double u = std::clamp(wa * a.u + wb * b.u + wc * c.u, double(margin), double(width - margin - 1));
                               double v = std::clamp(wa * a.v + wb * b.v + wc * c.v, double(margin), double(height - margin - 1));
                               auto pixel = PaperRotation::SampleBilinear(source, width, height, u, v);
                               samples[index][k] = Shade(pixel, wa * a.light + wb * b.light + wc * c.light);
                           });
        }
        std::vector<uint32_t> out(n, 0u);
        for (size_t i = 0; i < n; ++i)
            for (int shift = 0; shift < 32; shift += 8)
            {
                unsigned sum = 0;
                for (auto pixel : samples[i])
                    sum += (pixel >> shift) & 255u;
                out[i] |= ((sum + 2) / 4) << shift;
            }
        return out;
    }

    inline void BoxBlur(const std::vector<float> &src, std::vector<float> &dst,
                        int n, int radius, bool horizontal)
    {
        const float scale = 1.0f / (2 * radius + 1);
        for (int line = 0; line < n; ++line)
        {
            auto at = [&](int p) -> size_t
            { return horizontal ? size_t(line) * n + p : size_t(p) * n + line; };
            float sum = 0;
            for (int p = 0; p <= radius && p < n; ++p)
                sum += src[at(p)];
            for (int p = 0; p < n; ++p)
            {
                dst[at(p)] = sum * scale;
                if (p - radius >= 0)
                    sum -= src[at(p - radius)];
                if (p + radius + 1 < n)
                    sum += src[at(p + radius + 1)];
            }
        }
    }

    inline std::vector<uint32_t> RasterShadow(const Mesh &mesh, int canvas)
    {
        const size_t n = size_t(canvas) * canvas;
        std::vector<float> mask(n, 0.f), temp(n, 0.f);
        for (const auto &t : mesh.triangles)
        {
            const auto &a = mesh.vertices[t.a];
            const auto &b = mesh.vertices[t.b];
            const auto &c = mesh.vertices[t.c];
            RasterTriangle(a.shadow, b.shadow, c.shadow, canvas, false,
                           [&](int index, int, double, double, double)
                           { mask[index] = 1.f; });
        }
        // Two box passes approximate a soft Gaussian shadow. No RGB in shadow.
        for (int i = 0; i < 2; ++i)
        {
            BoxBlur(mask, temp, canvas, 5, true);
            BoxBlur(temp, mask, canvas, 5, false);
        }
        std::vector<uint32_t> out(n);
        for (size_t i = 0; i < n; ++i)
        {
            const auto a = static_cast<uint32_t>(std::lround(std::clamp(mask[i], 0.f, 1.f) * PaperMaterial::SHADOW_OPACITY * 255.0));
            out[i] = a << 24;
        }
        return out;
    }

    inline bool Present(HWND paper, HWND shadow, HDC screenDC, const uint32_t *source,
                        int width, int height, int margin, const PaperBending::State &bending, double angle,
                        int canvas, POINT *destination, bool &shadowReady, bool reuseShadow = false, bool supersample = true)
    {
        const auto mesh = Build(width, height, margin, bending, angle, canvas);
        const auto color = RasterPaper(mesh, source, width, height, margin, canvas, supersample);
        if (!PaperRotation::Present(paper, screenDC, color.data(), canvas, canvas, 0.0, canvas, destination))
            return false;
        if (!reuseShadow)
        {
            const auto shade = RasterShadow(mesh, canvas);
            shadowReady = PaperRotation::Present(shadow, screenDC, shade.data(), canvas, canvas, 0.0, canvas, destination);
        }
        return true;
    }
} // namespace PaperMesh
