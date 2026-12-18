#pragma once

#include <windows.h>

namespace PaperFormat
{
    inline constexpr int MIN_SIZE = 144;
    inline constexpr int MAX_SIZE = 624;

    inline constexpr const wchar_t *FONTS[] = {
        L"Segoe Print",
        L"Segoe UI",
        L"Tahoma",
        L"Consolas",
        L"Arial",
        L"Comic Sans MS"};

    struct PaperPreset
    {
        const wchar_t *name;
        int width;
        int height;
    };

    inline constexpr PaperPreset PRESETS[] = {
        {L"Small square", 204, 204},
        {L"Standard square", 280, 280},
        {L"Large square", 424, 424},
        {L"Landscape", 424, 244},
        {L"Portrait", 244, 424},
        {L"Wide strip", 524, 164}};
}
