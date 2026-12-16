cmake_minimum_required(VERSION 3.20)

project(PaperMess VERSION 0.2.0 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(PaperMess WIN32
    src/main.cpp
    src/PaperMess.rc
)

target_compile_definitions(PaperMess PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
)

target_link_libraries(PaperMess PRIVATE
    user32
    gdi32
)
