#pragma once

#include <windows.h>
#include <cmath>
#include <algorithm>
#include <cstdint>

constexpr int PAPER_CANVAS = 400;
constexpr double PAPER_PI = 3.14159265358979323846;

namespace PaperRotation
{
    inline uint32_t ReadPixel(
        const uint32_t* pixels,
        int width,
        int height,
        int x,
        int y)
    {
        if (x < 0 || x >= width ||
            y < 0 || y >= height)
            return 0;

        return pixels[y * width + x];
    }

    inline uint32_t SampleBilinear(
        const uint32_t* pixels,
        int width,
        int height,
        double x,
        double y)
    {
        if (x <= -1.0 || x >= width ||
            y <= -1.0 || y >= height)
            return 0;

        int x0 = static_cast<int>(std::floor(x));
        int y0 = static_cast<int>(std::floor(y));

        double fx = x - x0;
        double fy = y - y0;

        uint32_t p00 = ReadPixel(
            pixels, width, height, x0, y0);

        uint32_t p10 = ReadPixel(
            pixels, width, height, x0 + 1, y0);

        uint32_t p01 = ReadPixel(
            pixels, width, height, x0, y0 + 1);

        uint32_t p11 = ReadPixel(
            pixels, width, height, x0 + 1, y0 + 1);

        double w00 = (1.0 - fx) * (1.0 - fy);
        double w10 = fx * (1.0 - fy);
        double w01 = (1.0 - fx) * fy;
        double w11 = fx * fy;

        uint32_t result = 0;

        // Interpolate premultiplied BGRA channels.
        for (int shift = 0; shift < 32; shift += 8)
        {
            double value =
                ((p00 >> shift) & 255u) * w00 +
                ((p10 >> shift) & 255u) * w10 +
                ((p01 >> shift) & 255u) * w01 +
                ((p11 >> shift) & 255u) * w11;

            result |=
                static_cast<uint32_t>(value + 0.5)
                << shift;
        }

        return result;
    }

    inline void Rotate(
        const uint32_t* source,
        int width,
        int height,
        uint32_t* output,
        double angle)
    {
        if (width == PAPER_CANVAS &&
            height == PAPER_CANVAS &&
            angle == 0.0)
        {
            std::copy_n(
                source,
                PAPER_CANVAS * PAPER_CANVAS,
                output
            );

            return;
        }

        const double c = std::cos(angle);
        const double s = std::sin(angle);

        const double sourceCX = (width - 1) * 0.5;
        const double sourceCY = (height - 1) * 0.5;

        const double canvasCenter =
            (PAPER_CANVAS - 1) * 0.5;

        for (int y = 0; y < PAPER_CANVAS; ++y)
        {
            double dy = y - canvasCenter;

            for (int x = 0; x < PAPER_CANVAS; ++x)
            {
                double dx = x - canvasCenter;

                // Inverse rotation:
                // destination -> source coordinates.
                double u =
                    c * dx + s * dy + sourceCX;

                double v =
                    -s * dx + c * dy + sourceCY;

                output[y * PAPER_CANVAS + x] =
                    SampleBilinear(
                        source,
                        width,
                        height,
                        u,
                        v
                    );
            }
        }
    }

    inline bool Present(
        HWND hwnd,
        HDC screenDC,
        const uint32_t* source,
        int width,
        int height,
        double angle)
    {
        HDC dc = CreateCompatibleDC(screenDC);

        if (!dc)
            return false;

        BITMAPINFO info{};

        info.bmiHeader.biSize =
            sizeof(BITMAPINFOHEADER);

        info.bmiHeader.biWidth = PAPER_CANVAS;
        info.bmiHeader.biHeight = -PAPER_CANVAS;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;

        void* bits = nullptr;

        HBITMAP bitmap = CreateDIBSection(
            screenDC,
            &info,
            DIB_RGB_COLORS,
            &bits,
            nullptr,
            0
        );

        if (!bitmap || !bits)
        {
            if (bitmap)
                DeleteObject(bitmap);

            DeleteDC(dc);
            return false;
        }

        HGDIOBJ oldBitmap =
            SelectObject(dc, bitmap);

        if (!oldBitmap || oldBitmap == HGDI_ERROR)
        {
            DeleteObject(bitmap);
            DeleteDC(dc);
            return false;
        }

        Rotate(
            source,
            width,
            height,
            static_cast<uint32_t*>(bits),
            angle
        );

        SIZE size{ PAPER_CANVAS, PAPER_CANVAS };
        POINT origin{ 0, 0 };

        BLENDFUNCTION blend{};
        blend.BlendOp = AC_SRC_OVER;
        blend.SourceConstantAlpha = 255;
        blend.AlphaFormat = AC_SRC_ALPHA;

        BOOL result = UpdateLayeredWindow(
            hwnd,
            screenDC,
            nullptr,
            &size,
            dc,
            &origin,
            0,
            &blend,
            ULW_ALPHA
        );

        SelectObject(dc, oldBitmap);
        DeleteObject(bitmap);
        DeleteDC(dc);

        return result != FALSE;
    }
}
