#pragma once
#include <algorithm>
#include <deque>
#include <cstddef>

namespace PaperScheduler
{
    // UI-thread-only FIFO. A new request for an already queued view replaces its
    // pending frame implicitly: rendering reads the latest state, not old snapshots.
    template <class T>
    class Queue
    {
        std::deque<T *> items;

    public:
        bool Push(T *p)
        {
            if (!p || Contains(p))
                return false;
            items.push_back(p);
            return true;
        }
        bool Contains(const T *p) const { return std::find(items.begin(), items.end(), p) != items.end(); }
        void Forget(const T *p) { items.erase(std::remove(items.begin(), items.end(), p), items.end()); }
        T *Pop()
        {
            if (items.empty())
                return nullptr;
            auto p = items.front();
            items.pop_front();
            return p;
        }
        bool Empty() const { return items.empty(); }
        std::size_t Size() const { return items.size(); }
        void Clear() { items.clear(); }
    };
}