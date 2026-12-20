#include "platform/windows/Registry.h"
#include <windows.h>
#include <string>

namespace StartupRegistration
{
    namespace
    {
        constexpr wchar_t RunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
        constexpr wchar_t ValueName[] = L"PaperMess";
        // Must match the mode main() uses to skip the foreground restore.
        constexpr wchar_t Argument[] = L" --startup";

        // Grows the buffer so long install paths are never silently truncated.
        bool ExePath(std::wstring &out)
        {
            std::wstring buffer(MAX_PATH, L'\0');
            for (;;)
            {
                const DWORD n = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
                if (n == 0)
                    return false;
                if (n < buffer.size())
                {
                    buffer.resize(n);
                    out = std::move(buffer);
                    return true;
                }
                if (buffer.size() >= 32768)
                    return false;
                buffer.resize(buffer.size() * 2);
            }
        }

        bool Command(std::wstring &out)
        {
            std::wstring exe;
            if (!ExePath(exe))
                return false;
            out = L"\"" + exe + L"\"" + Argument;
            return true;
        }
    }

    bool IsEnabled()
    {
        std::wstring expected;
        if (!Command(expected))
            return false;
        DWORD bytes = 0;
        if (RegGetValueW(HKEY_CURRENT_USER, RunKey, ValueName, RRF_RT_REG_SZ, nullptr, nullptr, &bytes) != ERROR_SUCCESS ||
            bytes < sizeof(wchar_t))
            return false;
        std::wstring stored(bytes / sizeof(wchar_t), L'\0');
        if (RegGetValueW(HKEY_CURRENT_USER, RunKey, ValueName, RRF_RT_REG_SZ, nullptr, stored.data(), &bytes) != ERROR_SUCCESS)
            return false;
        stored.resize(wcsnlen(stored.c_str(), stored.size()));
        // Windows paths are case-insensitive; a stale path after moving the exe must not count.
        return _wcsicmp(stored.c_str(), expected.c_str()) == 0;
    }

    bool Enable()
    {
        std::wstring command;
        if (!Command(command))
            return false;
        return RegSetKeyValueW(HKEY_CURRENT_USER, RunKey, ValueName, REG_SZ, command.c_str(),
                               static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    }

    bool Disable()
    {
        const LONG result = RegDeleteKeyValueW(HKEY_CURRENT_USER, RunKey, ValueName);
        return result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND;
    }
}
