#pragma once

// Per-user "start with Windows" registration (HKCU\...\Run). No admin rights needed.
// The registered command is: "<this exe>" --startup
namespace StartupRegistration
{
    // True only when the Run entry exists and points at the currently running exe.
    bool IsEnabled();
    bool Enable();
    // Succeeds when the entry is removed or was already absent.
    bool Disable();
}
