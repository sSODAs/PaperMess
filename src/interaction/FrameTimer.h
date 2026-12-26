
#pragma once

#include <windows.h>
#include <chrono>
#include <algorithm>
#include <cstdlib>

namespace PaperTiming
{
    class FrameTimer
    {
        using Clock = std::chrono::steady_clock;

        static constexpr UINT TickMessage = WM_APP + 1;

        HWND window_ = nullptr;
        HANDLE timer_ = nullptr;
        PTP_WAIT wait_ = nullptr;

        void (*callback_)() = nullptr;

        bool running_ = false;
        UINT interval_ = 16;
        UINT_PTR generation_ = 0;

        Clock::time_point deadline_{};

        static void CALLBACK Ready(
            PTP_CALLBACK_INSTANCE,
            void *context,
            PTP_WAIT,
            TP_WAIT_RESULT result)
        {
            auto *self =
                static_cast<FrameTimer *>(context);

            if (result == WAIT_OBJECT_0)
            {
                PostMessageW(
                    self->window_,
                    TickMessage,
                    self->generation_,
                    0);
            }
        }

        static LRESULT CALLBACK WindowProc(
            HWND hwnd,
            UINT msg,
            WPARAM wp,
            LPARAM lp)
        {
            if (msg == WM_NCCREATE)
            {
                auto *cs =
                    reinterpret_cast<CREATESTRUCTW *>(lp);

                SetWindowLongPtrW(
                    hwnd,
                    GWLP_USERDATA,
                    reinterpret_cast<LONG_PTR>(
                        cs->lpCreateParams));

                return TRUE;
            }

            auto *self =
                reinterpret_cast<FrameTimer *>(
                    GetWindowLongPtrW(
                        hwnd, GWLP_USERDATA));

            if (self && msg == TickMessage)
            {
                if (self->running_ &&
                    wp == self->generation_)
                {
                    const auto generation =
                        self->generation_;

                    if (self->callback_)
                        self->callback_();

                    if (self->running_ &&
                        generation == self->generation_)
                    {
                        if (!self->Schedule())
                            self->Stop();
                    }
                }

                return 0;
            }

            return DefWindowProcW(hwnd, msg, wp, lp);
        }

        bool Schedule()
        {
            const auto now = Clock::now();

            // "16 ms" means one 60 Hz frame. A true 16 ms period runs at 62.5 Hz and
            // periodically lands two updates in one display refresh.
            const std::chrono::microseconds period(
                interval_ == 16 ? 16667 : (std::max)(1u, interval_) * 1000);
            deadline_ += period;
            // After a late frame, skip to the next slot instead of drifting.
            if (deadline_ <= now)
                deadline_ += period * ((now - deadline_) / period + 1);

            const auto ns =
                std::chrono::duration_cast<
                    std::chrono::nanoseconds>(
                    deadline_ - now)
                    .count();

            LARGE_INTEGER due{};

            due.QuadPart =
                -(std::max)(1LL, ns / 100LL);

            if (!SetWaitableTimer(
                    timer_, &due, 0,
                    nullptr, nullptr, FALSE))
                return false;

            SetThreadpoolWait(wait_, timer_, nullptr);

            return true;
        }

        bool Initialize()
        {
            if (window_ && timer_ && wait_)
                return true;

            WNDCLASSW wc{};
            wc.lpfnWndProc = WindowProc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.lpszClassName =
                L"PaperMess.FrameTimer";

            if (!RegisterClassW(&wc) &&
                GetLastError() !=
                    ERROR_CLASS_ALREADY_EXISTS)
                return false;

            window_ = CreateWindowExW(
                0, wc.lpszClassName, L"",
                0, 0, 0, 0, 0,
                HWND_MESSAGE, nullptr,
                wc.hInstance, this);

            if (!window_)
                return false;

            // High-resolution flag, Windows 10 1803+.
            timer_ = CreateWaitableTimerExW(
                nullptr, nullptr,
                0x00000002,
                TIMER_ALL_ACCESS);

            // Compatibility fallback.
            if (!timer_)
                timer_ = CreateWaitableTimerW(
                    nullptr, FALSE, nullptr);

            if (!timer_)
            {
                Shutdown();
                return false;
            }

            wait_ = CreateThreadpoolWait(
                Ready, this, nullptr);

            if (!wait_)
            {
                Shutdown();
                return false;
            }

            return true;
        }

    public:
        FrameTimer() = default;

        FrameTimer(const FrameTimer &) = delete;
        FrameTimer &operator=(
            const FrameTimer &) = delete;

        ~FrameTimer()
        {
            Shutdown();
        }

        bool Start(UINT ms, void (*callback)())
        {
            if (running_)
                return true;

            if (!Initialize())
                return false;

            interval_ = ms;
            callback_ = callback;

            ++generation_;
            running_ = true;
            deadline_ = Clock::now();

            if (!Schedule())
            {
                Stop();
                return false;
            }

            return true;
        }

        void SetInterval(UINT ms)
        {
            if (interval_ != ms)
            {
                interval_ = ms;
                deadline_ = Clock::now();
            }
        }

        bool Running() const
        {
            return running_;
        }

        void Stop()
        {
            running_ = false;

            if (wait_)
            {
                SetThreadpoolWait(
                    wait_, nullptr, nullptr);

                WaitForThreadpoolWaitCallbacks(
                    wait_, TRUE);
            }

            if (timer_)
                CancelWaitableTimer(timer_);

            ++generation_;
        }

        void Shutdown()
        {
            Stop();

            if (wait_)
            {
                CloseThreadpoolWait(wait_);
                wait_ = nullptr;
            }

            if (timer_)
            {
                CloseHandle(timer_);
                timer_ = nullptr;
            }

            if (window_)
            {
                DestroyWindow(window_);
                window_ = nullptr;
            }
        }
    };
}
