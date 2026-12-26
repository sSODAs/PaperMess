#include "app/Entry.h"

int WINAPI wWinMain(
    HINSTANCE instance,
    HINSTANCE,
    PWSTR commandLine,
    int)
{
    return PaperMessRun(instance, commandLine);
}
