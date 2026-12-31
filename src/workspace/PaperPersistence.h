#pragma once
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>
#include <utility>
#include "model/PaperImageTransform.h"

namespace PaperPersistence
{
    using Bytes = std::vector<uint8_t>;
    constexpr uint32_t MAX_NOTES = 512, MAX_TEXT = 4096, MAX_TITLE = 64;
    constexpr size_t MAX_FILE = 64u * 1024u * 1024u;
    struct Style
    {
        uint32_t size = 16, face = 0, ink = 0, weight = 400, decoration = 0;
        uint32_t highlight = 0;
        bool operator==(const Style &) const = default;
    };
    struct Record
    {
        int32_t x = 0, y = 0; // center in virtual-desktop physical pixels
        uint32_t width = 280, height = 280, color = 0, hAlign = 0, vAlign = 0;
        uint32_t folder = 0;
        bool wantsView = true;
        bool floating = true; // v1/v2 migration preserves the old topmost behavior
        Style base;
        uint64_t modified = 0;
        double angle = 0, rest = 0;
        std::u16string title;
        std::u16string text;
        std::u16string imageFile;
        ImageGeometry::Transform imageTransform;
        bool imageBehindText = false;
        std::vector<Style> styles;
        std::vector<uint32_t> paragraphs;
        bool operator==(const Record &) const = default;
    };
    // Folder indices are stable; Inbox is index zero. V1 migrates to Inbox.
    constexpr uint32_t MAX_FOLDERS = 128, MAX_FOLDER_NAME = 64;
    struct Workspace : std::vector<Record>
    {
        std::vector<std::u16string> folders{u"Inbox"};
    };
    inline bool ValidFolders(const std::vector<std::u16string> &fs)
    {
        if (fs.empty() || fs.size() > MAX_FOLDERS || fs[0] != u"Inbox")
            return false;
        for (size_t i = 0; i < fs.size(); ++i)
        {
            const auto &f = fs[i];
            if (f.empty() || f.size() > MAX_FOLDER_NAME || f.front() == u' ' || f.back() == u' ')
                return false;
            for (auto c : f)
                if (c < 32 || c == 127)
                    return false;
            if (std::find(fs.begin(), fs.begin() + i, f) != fs.begin() + i)
                return false;
        }
        return true;
    }
    inline void Put32(Bytes &b, uint32_t v)
    {
        for (int i = 0; i < 4; ++i)
            b.push_back(uint8_t(v >> (i * 8)));
    }
    inline void Put64(Bytes &b, uint64_t v)
    {
        for (int i = 0; i < 8; ++i)
            b.push_back(uint8_t(v >> (i * 8)));
    }
    inline uint32_t Hash(const uint8_t *p, size_t n)
    {
        uint32_t h = 2166136261u;
        for (size_t i = 0; i < n; ++i)
            h = (h ^ p[i]) * 16777619u;
        return h;
    }
    inline bool ValidStyle(const Style &s) { return s.size >= 12 && s.size <= 48 && s.face < 6 && s.ink <= 0xFFFFFFu && s.decoration <= 2 && s.highlight <= 5 && (s.weight == 300 || s.weight == 400 || s.weight == 600 || s.weight == 700); }
    inline bool ValidTitle(const std::u16string &title)
    {
        if (title.size() > MAX_TITLE)
            return false;
        for (char16_t c : title)
            if (c < 32 || c == 127)
                return false;
        return true;
    }
    inline bool ValidImageFile(const std::u16string &s)
    {
        if (s.empty()) return true;
        if (s.size() > 128 || s.front() != u'{' || s.find(u'}') == s.npos) return false;
        for (char16_t c : s)
            if (!(c >= u'0' && c <= u'9') && !(c >= u'a' && c <= u'z') &&
                !(c >= u'A' && c <= u'Z') && c != u'{' && c != u'}' && c != u'-' && c != u'.') return false;
        return true;
    }
    inline bool Valid(const Record &r)
    {
        if (!ValidTitle(r.title) || !ValidImageFile(r.imageFile) || !ImageGeometry::Valid(r.imageTransform) ||
            (r.imageFile.empty() && !r.imageTransform.Automatic()))
            return false;
        if (r.width < 144 || r.width > 624 || r.height < 144 || r.height > 624 || (r.width & 1) || (r.height & 1) || r.color >= 5 || r.hAlign > 3 || r.vAlign > 2 || !ValidStyle(r.base) || !std::isfinite(r.angle) || std::abs(r.angle) > 3.141593 || !std::isfinite(r.rest) || r.rest < 0 || r.rest > 0.8 || r.text.size() > MAX_TEXT || r.styles.size() != r.text.size() || r.paragraphs.size() != r.text.size() + 1)
            return false;
        for (auto &s : r.styles)
            if (!ValidStyle(s))
                return false;
        for (auto p : r.paragraphs)
            if (p > 3)
                return false;
        return true;
    }
    inline bool Encode(const Workspace &ws, Bytes &out)
    {
        if (ws.size() > MAX_NOTES || !ValidFolders(ws.folders))
            return false;
        Bytes b{'P', 'M', 'S', 'W'};
        // Keep writing v8 until a highlight needs the extended style flags.
        const bool highlights = std::any_of(ws.begin(), ws.end(), [](const Record &r) {
            return r.base.highlight || std::any_of(r.styles.begin(), r.styles.end(),
                [](const Style &s) { return s.highlight != 0; });
        });
        const bool layers = std::any_of(ws.begin(), ws.end(), [](const Record &r) { return r.imageBehindText; });
        Put32(b, layers ? 10 : highlights ? 9 : 8);
        Put32(b, uint32_t(ws.size()));
        Put32(b, uint32_t(ws.folders.size()));
        for (const auto &f : ws.folders)
        {
            Put32(b, uint32_t(f.size()));
            for (char16_t c : f)
            {
                b.push_back(uint8_t(c));
                b.push_back(uint8_t(c >> 8));
            }
        }
        auto style = [&](const Style &s)
        {Put32(b,s.size);Put32(b,s.face);Put32(b,s.ink);Put32(b,s.weight);Put32(b,s.decoration | (s.highlight << 8)); };
        for (auto &r : ws)
        {
            if (!Valid(r) || r.folder >= ws.folders.size())
                return false;
            Put32(b, r.folder);
            Put32(b, r.wantsView ? 1u : 0u);
            Put32(b, r.floating ? 1u : 0u);
            Put32(b, uint32_t(r.title.size()));
            for (char16_t c : r.title)
            {
                b.push_back(uint8_t(c));
                b.push_back(uint8_t(c >> 8));
            }
            Put32(b, std::bit_cast<uint32_t>(r.x));
            Put32(b, std::bit_cast<uint32_t>(r.y));
            Put32(b, r.width);
            Put32(b, r.height);
            Put32(b, r.color);
            Put32(b, r.hAlign);
            Put32(b, r.vAlign);
            Put64(b, r.modified);
            style(r.base);
            Put64(b, std::bit_cast<uint64_t>(r.angle));
            Put64(b, std::bit_cast<uint64_t>(r.rest));
            Put32(b, uint32_t(r.text.size()));
            for (char16_t c : r.text)
            {
                b.push_back(uint8_t(c));
                b.push_back(uint8_t(c >> 8));
            }
            for (auto &s : r.styles)
                style(s);
            for (auto p : r.paragraphs)
                Put32(b, p);
            Put32(b, uint32_t(r.imageFile.size()));
            for (char16_t c : r.imageFile)
            {
                b.push_back(uint8_t(c));
                b.push_back(uint8_t(c >> 8));
            }
            Put32(b,std::bit_cast<uint32_t>(r.imageTransform.x));
            Put32(b,std::bit_cast<uint32_t>(r.imageTransform.y));
            Put32(b,std::bit_cast<uint32_t>(r.imageTransform.width));
            Put32(b,std::bit_cast<uint32_t>(r.imageTransform.height));
            if (layers) Put32(b, r.imageBehindText ? 1u : 0u);
        }
        if (b.size() + 4 > MAX_FILE)
            return false;
        Put32(b, Hash(b.data(), b.size()));
        out = std::move(b);
        return true;
    }
    struct Reader
    {
        const Bytes &b;
        size_t at = 0, end;
        bool ok = true;
        uint64_t Get(unsigned n)
        {
            if (!ok || n > end - at)
            {
                ok = false;
                return 0;
            }
            uint64_t v = 0;
            for (unsigned i = 0; i < n; ++i)
                v |= uint64_t(b[at++]) << (i * 8);
            return v;
        }
        uint32_t U32() { return uint32_t(Get(4)); }
        Style ReadStyle(uint32_t version)
        {
            Style s;
            s.size = U32();
            s.face = U32();
            s.ink = U32();
            if (version >= 5)
                s.weight = U32();
            if (version >= 6)
                s.decoration = U32();
            if (version >= 9)
            {
                s.highlight = s.decoration >> 8;
                s.decoration &= 255;
            }
            return s;
        }
    };
    inline bool Decode(const Bytes &b, Workspace &out)
    {
        if (b.size() < 16 || b.size() > MAX_FILE || b[0] != 'P' || b[1] != 'M' || b[2] != 'S' || b[3] != 'W')
            return false;
        Reader tail{b, b.size() - 4, b.size()};
        if (tail.U32() != Hash(b.data(), b.size() - 4))
            return false;
        Reader rd{b, 4, b.size() - 4};
        const auto version = rd.U32();
        if (version < 1 || version > 10)
            return false;
        auto count = rd.U32();
        if (count > MAX_NOTES)
            return false;
        Workspace ws;
        ws.reserve(count);
        if (version >= 2)
        {
            auto folders = rd.U32();
            if (!rd.ok || !folders || folders > MAX_FOLDERS)
                return false;
            ws.folders.clear();
            for (uint32_t i = 0; i < folders; ++i)
            {
                auto n = rd.U32();
                if (!rd.ok || !n || n > MAX_FOLDER_NAME || size_t(n) * 2 > rd.end - rd.at)
                    return false;
                std::u16string f;
                for (uint32_t j = 0; j < n; ++j)
                    f.push_back(char16_t(rd.Get(2)));
                ws.folders.push_back(std::move(f));
            }
            if (!ValidFolders(ws.folders))
                return false;
        }
        for (uint32_t i = 0; i < count; ++i)
        {
            Record r;
            if (version >= 2)
            {
                r.folder = rd.U32();
                auto visible = rd.U32();
                if (!rd.ok || r.folder >= ws.folders.size() || visible > 1)
                    return false;
                r.wantsView = visible != 0;
            }
            if (version >= 3)
            {
                auto mode = rd.U32();
                if (!rd.ok || mode > 1)
                    return false;
                r.floating = mode != 0;
            }
            if (version >= 4)
            {
                auto len = rd.U32();
                if (!rd.ok || len > MAX_TITLE || size_t(len) * 2 > rd.end - rd.at)
                    return false;
                for (uint32_t j = 0; j < len; ++j)
                    r.title.push_back(char16_t(rd.Get(2)));
                if (!ValidTitle(r.title))
                    return false;
            }
            r.x = std::bit_cast<int32_t>(rd.U32());
            r.y = std::bit_cast<int32_t>(rd.U32());
            r.width = rd.U32();
            r.height = rd.U32();
            r.color = rd.U32();
            r.hAlign = rd.U32();
            r.vAlign = rd.U32();
            if (version >= 6)
                r.modified = rd.Get(8);
            r.base = rd.ReadStyle(version);
            r.angle = std::bit_cast<double>(rd.Get(8));
            r.rest = std::bit_cast<double>(rd.Get(8));
            auto n = rd.U32();
            if (!rd.ok || n > MAX_TEXT || size_t(n) * (version >= 6 ? 26u : version >= 5 ? 22u
                                                                                         : 18u) +
                                                  4 >
                                              rd.end - rd.at)
                return false;
            r.text.reserve(n);
            r.styles.reserve(n);
            r.paragraphs.reserve(n + 1);
            for (uint32_t j = 0; j < n; ++j)
                r.text.push_back(char16_t(rd.Get(2)));
            for (uint32_t j = 0; j < n; ++j)
                r.styles.push_back(rd.ReadStyle(version));
            for (uint32_t j = 0; j <= n; ++j)
                r.paragraphs.push_back(rd.U32());
            if (version >= 7)
            {
                const auto len = rd.U32();
                if (!rd.ok || len > 128 || size_t(len)*2 > rd.end-rd.at) return false;
                for (uint32_t j=0;j<len;++j) r.imageFile.push_back(char16_t(rd.Get(2)));
            }
            if (version >= 8)
            {
                r.imageTransform.x=std::bit_cast<float>(rd.U32());
                r.imageTransform.y=std::bit_cast<float>(rd.U32());
                r.imageTransform.width=std::bit_cast<float>(rd.U32());
                r.imageTransform.height=std::bit_cast<float>(rd.U32());
            }
            if (version >= 10) {
                const auto layer = rd.U32();
                if (layer > 1) return false;
                r.imageBehindText = layer != 0;
            }
            if (!rd.ok || !Valid(r))
                return false;
            ws.push_back(std::move(r));
        }
        if (!rd.ok || rd.at != rd.end)
            return false;
        out = std::move(ws);
        return true;
    }
}
#ifdef _WIN32
#include <windows.h>
#include <filesystem>
namespace PaperPersistence
{
    inline std::filesystem::path Directory()
    {
        DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
        if (!n)
            return {};
        std::wstring s(n, L'\0');
        DWORD got = GetEnvironmentVariableW(L"LOCALAPPDATA", s.data(), n);
        if (!got || got >= n)
            return {};
        s.resize(got);
        return std::filesystem::path(s) / L"PaperMess";
    }
    enum class ReadStatus
    {
        Missing,
        Invalid,
        Valid
    };
    inline ReadStatus Read(const std::filesystem::path &path, Bytes &bytes, Workspace &ws)
    {
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE)
        {
            auto e = GetLastError();
            return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? ReadStatus::Missing : ReadStatus::Invalid;
        }
        LARGE_INTEGER n{};
        bool ok = GetFileSizeEx(h, &n) && n.QuadPart >= 16 && n.QuadPart <= static_cast<LONGLONG>(MAX_FILE);
        Bytes b;
        DWORD got = 0;
        if (ok)
        {
            b.resize(size_t(n.QuadPart));
            ok = ReadFile(h, b.data(), DWORD(b.size()), &got, nullptr) && got == b.size();
        }
        CloseHandle(h);
        if (!ok || !Decode(b, ws))
            return ReadStatus::Invalid;
        bytes = std::move(b);
        return ReadStatus::Valid;
    }
    inline bool AtomicWrite(const std::filesystem::path &path, const Bytes &bytes)
    {
        auto tmp = path;
        tmp += L".tmp";
        HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return false;
        DWORD wrote = 0;
        bool ok = WriteFile(h, bytes.data(), DWORD(bytes.size()), &wrote, nullptr) && wrote == bytes.size() && FlushFileBuffers(h);
        if (!CloseHandle(h))
            ok = false;
        if (ok)
            ok = MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
        if (!ok)
            DeleteFileW(tmp.c_str());
        return ok;
    }
}
#endif
