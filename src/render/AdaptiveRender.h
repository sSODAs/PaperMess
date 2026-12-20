
#pragma once

#include <windows.h>
#include <algorithm>
#include <cmath>

namespace AdaptiveRender
{
    enum class Profile
    {
        Low,
        Balanced,
        High
    };

    struct Settings
    {
        UINT frameMs;
        double budgetMs;
    };

    inline Settings GetSettings(Profile profile)
    {
        switch (profile)
        {
        case Profile::Low:
            return {33, 20.0};

        case Profile::Balanced:
            return {16, 10.0};

        case Profile::High:
            return {16, 13.0};
        }

        return {16, 10.0};
    }

    class Controller
    {
    private:
        Profile profile_ = Profile::Balanced;

        double averageMs_ = 0.0;

        unsigned slowFrames_ = 0;
        unsigned fastFrames_ = 0;

        ULONGLONG lastChange_ = 0;

        bool memoryPressure_ = false;

        void ChangeProfile(Profile next)
        {
            if (profile_ == next)
                return;

            profile_ = next;

            slowFrames_ = 0;
            fastFrames_ = 0;

            lastChange_ = GetTickCount64();
        }

    public:
        Profile GetProfile() const
        {
            return profile_;
        }

        Settings Current() const
        {
            return GetSettings(profile_);
        }

        double AverageMs() const
        {
            return averageMs_;
        }

        void SetMemoryPressure(bool pressure)
        {
            memoryPressure_ = pressure;
        }

        bool HasMemoryPressure() const
        {
            return memoryPressure_;
        }

        void Observe(double frameMs, bool backlog = false)
        {
            if (!std::isfinite(frameMs) || frameMs < 0.0)
                return;

            averageMs_ = averageMs_ == 0.0
                             ? frameMs
                             : averageMs_ * 0.9 + frameMs * 0.1;

            const ULONGLONG now = GetTickCount64();

            if (now - lastChange_ < 2000)
                return;

            const auto settings = Current();

            const bool overloaded =
                averageMs_ > settings.frameMs * 0.80;

            const bool underloaded =
                !backlog &&
                averageMs_ < settings.frameMs * 0.40;

            if (profile_ == Profile::Balanced && backlog)
            {
                ChangeProfile(Profile::High);
                return;
            }

            if (overloaded ||
                (profile_ == Profile::High && backlog))
            {
                ++slowFrames_;
                fastFrames_ = 0;
            }
            else if (underloaded)
            {
                ++fastFrames_;
                slowFrames_ = 0;
            }
            else
            {
                slowFrames_ = 0;
                fastFrames_ = 0;
            }

            if (slowFrames_ >= 30)
            {
                if (profile_ != Profile::Low)
                    ChangeProfile(Profile::Low);

                slowFrames_ = 0;
            }
            else if (fastFrames_ >= 120)
            {
                if (profile_ == Profile::Low)
                    ChangeProfile(Profile::Balanced);
                else if (profile_ == Profile::High)
                    ChangeProfile(Profile::Balanced);

                fastFrames_ = 0;
            }
        }
    };

    inline Controller controller;
}
