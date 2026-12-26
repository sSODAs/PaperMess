cmake_minimum_required(VERSION 3.20)

project(PaperMess VERSION 0.3.5 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Everything except the exe launcher lives in a DLL. The exe only calls
# PaperMessRun(), so no state is shared across the DLL boundary.
add_library(PaperMessCore SHARED
    src/app/Application.cpp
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

target_include_directories(PaperMessCore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")

# PUBLIC: the launcher must be compiled with the same character set as the library.
target_compile_definitions(PaperMessCore PUBLIC
    UNICODE
    _UNICODE
    NOMINMAX
)

target_link_libraries(PaperMessCore PRIVATE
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

add_executable(PaperMess WIN32
    src/main.cpp
)

target_link_libraries(PaperMess PRIVATE PaperMessCore)

set_target_properties(PaperMessCore PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)

install(TARGETS PaperMess
    RUNTIME DESTINATION .
)

install(FILES $<TARGET_RUNTIME_DLLS:PaperMess>
    DESTINATION .
)

# install(DIRECTORY ${CMAKE_SOURCE_DIR}/resources
#     DESTINATION .
# )