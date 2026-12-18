#pragma once
#include <array>
#include <vector>
#include <cstdint>
#include <cstddef>
#include <utility>

namespace PaperRenderCache
{
    // UI-thread-only bounded LRU. Owners are explicitly forgotten on view destruction.
    template <class Key, std::size_t Capacity = 8>
    class TextureCache
    {
        static_assert(Capacity > 0);
        struct Entry
        {
            const void *owner = nullptr;
            Key key{};
            std::vector<uint32_t> pixels;
            uint64_t used = 0;
        };
        std::array<Entry, Capacity> entries{};
        uint64_t clock = 0;

    public:
        const std::vector<uint32_t> *Find(const void *owner, const Key &key)
        {
            if (!owner)
                return nullptr;
            for (auto &e : entries)
                if (e.owner == owner && e.key == key)
                {
                    e.used = ++clock;
                    return &e.pixels;
                }
            return nullptr;
        }
        const std::vector<uint32_t> &Store(const void *owner, Key key, std::vector<uint32_t> pixels)
        {
            Entry *victim = &entries[0];
            for (auto &e : entries)
            {
                if (e.owner == owner)
                {
                    victim = &e;
                    break;
                }
                if (!e.owner || e.used < victim->used)
                    victim = &e;
            }
            *victim = Entry{owner, std::move(key), std::move(pixels), ++clock};
            return victim->pixels;
        }
        void Forget(const void *owner)
        {
            for (auto &e : entries)
                if (e.owner == owner)
                    e = Entry{};
        }
        void Clear()
        {
            for (auto &e : entries)
                e = Entry{};
            clock = 0;
        }
        std::size_t Size() const
        {
            std::size_t n = 0;
            for (const auto &e : entries)
                if (e.owner)
                    ++n;
            return n;
        }
    };

    template <std::size_t Rows>
    struct ShadowKey
    {
        int width = 0, height = 0, canvas = 0, pins = 0;
        bool curved = false;
        double rotation = 0, lift = 0;
        std::array<double, Rows> angles{};
        bool operator==(const ShadowKey &) const = default;
    };
}
