#pragma once
#include "app/AppContext.h"
#include <objidl.h>
#include <gdiplus.h>
#include <cstdlib>
#include <cstring>

// Shared Windows-composited UI material. Only chrome uses glass; NoteRenderer's
// layered paper/shadow surfaces and GPU device are not touched.
namespace AcrylicSurface
{
    inline constexpr DWORD NoFill = 0x01000000u;
    inline constexpr DWORD Tint = 0xB8F5F5F5u; // ABGR: light neutral, 72% tint
    inline constexpr wchar_t Property[] = L"PaperMess.AcrylicSurface";
    enum class Backend : INT_PTR
    {
        Solid = 0,
        Accent = 1,
        System = 2
    };
    namespace Detail
    {
        struct AccentPolicy
        {
            int state, flags;
            DWORD color;
            int animation;
        };
        struct AttributeData
        {
            int id;
            void *data;
            SIZE_T size;
        };
        using SetCompositionAttribute = BOOL(WINAPI *)(HWND, AttributeData *);
        inline bool Accent(HWND h, int state, DWORD tint)
        {
            // Dynamic lookup: older Windows versions do not export this entry.
            static auto fn = reinterpret_cast<SetCompositionAttribute>(
                GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
            if (!fn)
                return false;
            AccentPolicy policy{state, state ? 2 : 0, tint, 0};
            AttributeData data{19, &policy, sizeof(policy)};
            return fn(h, &data) != FALSE;
        }
    }
    inline Backend Current(HWND h)
    {
        return static_cast<Backend>(reinterpret_cast<INT_PTR>(GetPropW(h, Property)));
    }
    inline bool Active(HWND h) { return Current(h) != Backend::Solid; }
    // PAPERMESS_ACRYLIC=off  -> no live blur anywhere (solid surfaces).
    // PAPERMESS_ACRYLIC=all  -> also blur transient popup menus (default: sidebar/panels only).
    inline bool PolicyIs(const wchar_t *value)
    {
        const wchar_t *v = _wgetenv(L"PAPERMESS_ACRYLIC");
        return v && _wcsicmp(v, value) == 0;
    }
    inline bool EffectsAllowed()
    {
        if (PolicyIs(L"off"))
            return false;
        HIGHCONTRASTW hc{sizeof(hc)};
        if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON))
            return false;
        DWORD enabled = 1, size = sizeof(enabled);
        if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                         L"EnableTransparency", RRF_RT_REG_DWORD, nullptr, &enabled, &size) == ERROR_SUCCESS &&
            !enabled)
            return false;
        BOOL composed = FALSE;
        return SUCCEEDED(DwmIsCompositionEnabled(&composed)) && composed;
    }
    // Popup menus are created and destroyed on every hover/click and sit on top of
    // the already-blurred sidebar. Measured on a hybrid GPU laptop, stacking live
    // acrylic like this roughly halves DWM frame rate and spikes frames to 250 ms,
    // which is where the driver stalls were reported. Keep menus solid by default.
    inline bool MenuGlassAllowed() { return EffectsAllowed() && PolicyIs(L"all"); }
    inline void Clear(HWND h)
    {
        const auto mode = Current(h);
        if (mode == Backend::Accent)
            Detail::Accent(h, 0, 0);
        if (mode == Backend::System)
        {
            const DWORD off = 1;
            DwmSetWindowAttribute(h, 38, &off, sizeof(off));
            MARGINS margins{};
            DwmExtendFrameIntoClientArea(h, &margins);
        }
        RemovePropW(h, Property);
    }
    inline Backend Apply(HWND h)
    {
        Clear(h);
        if (!EffectsAllowed())
            return Backend::Solid;
        Backend mode = Backend::Solid;
        // Accent delivers a real background-dependent blur on borderless popups.
        // DWM's documented transient backdrop is the fallback when unavailable.
        if (Detail::Accent(h, 4, Tint))
            mode = Backend::Accent;
        else
        {
            DWORD backdrop = 3;
            MARGINS margins{-1, -1, -1, -1};
            if (SUCCEEDED(DwmSetWindowAttribute(h, 38, &backdrop, sizeof(backdrop))) &&
                SUCCEEDED(DwmExtendFrameIntoClientArea(h, &margins)))
                mode = Backend::System;
            else
            {
                const DWORD off = 1;
                DwmSetWindowAttribute(h, 38, &off, sizeof(off));
                MARGINS zero{};
                DwmExtendFrameIntoClientArea(h, &zero);
            }
        }
        if (mode != Backend::Solid && !SetPropW(h, Property, reinterpret_cast<HANDLE>(static_cast<INT_PTR>(mode))))
        {
            if (mode == Backend::Accent)
                Detail::Accent(h, 0, 0);
            else
            {
                const DWORD off = 1;
                DwmSetWindowAttribute(h, 38, &off, sizeof(off));
                MARGINS zero{};
                DwmExtendFrameIntoClientArea(h, &zero);
            }
            mode = Backend::Solid;
        }
        return mode;
    }
    inline void NoChrome(HWND h)
    {
        const DWORD border = 0xFFFFFFFEu, corners = 2; // DWMWCP_ROUND
        DwmSetWindowAttribute(h, 34, &border, sizeof(border));
        DwmSetWindowAttribute(h, 33, &corners, sizeof(corners));
    }
    // Copy the premultiplied ARGB bits into the redirected surface, not a
    // Graphics(HDC).DrawImage (which would flatten transparent pixels).
    template <class Draw>
    inline bool Paint(HDC screen, int w, int h, Draw &&draw)
    {
        if (w <= 0 || h <= 0)
            return false;
        HDC mem = CreateCompatibleDC(screen);
        if (!mem)
            return false;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = w;
        info.bmiHeader.biHeight = -h;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void *bits = nullptr;
        HBITMAP bm = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!bm || !bits)
        {
            if (bm)
                DeleteObject(bm);
            DeleteDC(mem);
            return false;
        }
        auto old = SelectObject(mem, bm);
        if (!old || old == HGDI_ERROR)
        {
            DeleteObject(bm);
            DeleteDC(mem);
            return false;
        }
        std::memset(bits, 0, size_t(w) * h * 4);
        bool ok = false;
        {
            Gdiplus::Bitmap frame(w, h, w * 4, PixelFormat32bppPARGB, static_cast<BYTE *>(bits));
            Gdiplus::Graphics g(&frame);
            if (frame.GetLastStatus() == Gdiplus::Ok && g.GetLastStatus() == Gdiplus::Ok)
            {
                draw(g);
                g.Flush(Gdiplus::FlushIntentionSync);
                ok = true;
            }
        }
        if (ok)
            ok = BitBlt(screen, 0, 0, w, h, mem, 0, 0, SRCCOPY) != FALSE;
        SelectObject(mem, old);
        DeleteObject(bm);
        DeleteDC(mem);
        return ok;
    }
}
