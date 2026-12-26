#pragma once
#include <windows.h>

// The whole application lives in PaperMessCore.dll. The exe only calls this, so
// no global or inline variable is ever shared (and duplicated) across the DLL boundary.
#ifdef PaperMessCore_EXPORTS
#define PAPERMESS_API __declspec(dllexport)
#else
#define PAPERMESS_API __declspec(dllimport)
#endif

PAPERMESS_API int PaperMessRun(HINSTANCE instance, PWSTR commandLine);
