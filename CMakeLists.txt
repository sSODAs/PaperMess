cmake_minimum_required(VERSION 3.20)

project(PaperMess VERSION 0.3.5 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(PaperMess WIN32
    src/main.cpp
    src/render/NoteRenderer.cpp
    src/render/SharedGpuRenderer.cpp
    src/interaction/NoteInteraction.cpp
    src/interaction/NoteScheduler.cpp
    src/window/WindowLayers.cpp
    src/window/NoteWindow.cpp
    src/workspace/WorkspaceStore.cpp
    src/ui/PaperSidebar.cpp
    src/ui/AcrylicMenu.cpp
    src/diagnostics/Diagnostics.cpp
    src/platform/windows/Registry.cpp
)

target_include_directories(PaperMess PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

target_compile_definitions(PaperMess PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
)

target_link_libraries(PaperMess PRIVATE
    user32
    gdi32
    comdlg32
    dwmapi
    gdiplus
    dwrite
    d2d1
    d3d11
    dcomp
    dxgi
    d3dcompiler
    advapi32
    windowscodecs
    ole32
    shell32
)
