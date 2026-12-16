#pragma once

#include <windows.h>

namespace PaperFormat
{
    constexpr int MIN_SIZE = 144;
    constexpr int MAX_SIZE = 624;

    constexpr int FONT_SIZES[] = {
        12, 14, 16, 18, 20, 23,
        26, 28, 32, 36, 40, 48
    };

    constexpr const wchar_t* FONTS[] = {
        L"Segoe Print",
        L"Segoe UI",
        L"Tahoma",
        L"Consolas",
        L"Arial",
        L"Comic Sans MS"
    };

    constexpr const wchar_t* H_ALIGN[] = {
        L"Left",
        L"Center",
        L"Right"
    };

    constexpr const wchar_t* V_ALIGN[] = {
        L"Top",
        L"Middle",
        L"Bottom"
    };

    constexpr UINT H_FLAGS[] = {
        DT_LEFT,
        DT_CENTER,
        DT_RIGHT
    };

    struct PaperPreset
    {
        const wchar_t* name;
        int width;
        int height;
    };

    constexpr PaperPreset PRESETS[] = {
        { L"Small square",    204, 204 },
        { L"Standard square", 280, 280 },
        { L"Large square",    424, 424 },
        { L"Landscape",       424, 244 },
        { L"Portrait",        244, 424 },
        { L"Wide strip",      524, 164 }
    };
}
