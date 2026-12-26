#pragma once
#include "app/AppContext.h"
#include "workspace/PaperPersistence.h"
namespace WorkspaceStore
{
    extern bool enabled;
    inline constexpr UINT_PTR TIMER = 0x6101;
    inline constexpr UINT INTERVAL_MS = 2000;
    bool Capture(PaperPersistence::Workspace &ws);
    void Start(bool createDefault = true);
}
int RunStartupRestoreTest();
int RunCrashRecoveryTest(bool writer);
