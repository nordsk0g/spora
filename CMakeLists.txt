cmake_minimum_required(VERSION 3.20)

project(Spora LANGUAGES CXX)

add_executable(Spora WIN32
    src/main.cpp
)

target_compile_features(Spora PRIVATE cxx_std_17)
target_compile_definitions(Spora PRIVATE UNICODE _UNICODE)
target_link_libraries(Spora PRIVATE comctl32 comdlg32 shell32 ole32)

if (MSVC)
    target_compile_options(Spora PRIVATE /W4 /permissive-)
else()
    target_compile_options(Spora PRIVATE -Wall -Wextra -pedantic)
endif()

if (MINGW)
    target_link_options(Spora PRIVATE
        -municode
        -static
        -static-libgcc
        -static-libstdc++
    )
endif()
