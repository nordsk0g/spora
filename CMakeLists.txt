cmake_minimum_required(VERSION 3.20)

project(Spora LANGUAGES CXX)

enable_testing()

add_executable(Spora WIN32
    src/main.cpp
)

target_compile_features(Spora PRIVATE cxx_std_17)
target_compile_definitions(Spora PRIVATE UNICODE _UNICODE)
target_link_libraries(Spora PRIVATE comctl32 comdlg32 shell32 ole32)

add_executable(SporaTests
    tests/spora_tests.cpp
)

target_compile_features(SporaTests PRIVATE cxx_std_17)
target_compile_definitions(SporaTests PRIVATE UNICODE _UNICODE)
target_link_libraries(SporaTests PRIVATE comctl32 comdlg32 shell32 ole32)

if (MSVC)
    target_compile_options(Spora PRIVATE /W4 /permissive-)
    target_compile_options(SporaTests PRIVATE /W4 /permissive-)
else()
    target_compile_options(Spora PRIVATE -Wall -Wextra -pedantic)
    target_compile_options(SporaTests PRIVATE -Wall -Wextra -pedantic)
endif()

if (MINGW)
    target_link_options(Spora PRIVATE
        -municode
        -static
        -static-libgcc
        -static-libstdc++
    )

    target_link_options(SporaTests PRIVATE
        -static
        -static-libgcc
        -static-libstdc++
    )
endif()

find_program(WINE_EXECUTABLE wine)
if (WINE_EXECUTABLE AND CMAKE_CROSSCOMPILING)
    add_test(NAME SporaTests COMMAND "${WINE_EXECUTABLE}" "$<TARGET_FILE:SporaTests>")
elseif (NOT CMAKE_CROSSCOMPILING)
    add_test(NAME SporaTests COMMAND SporaTests)
else()
    message(STATUS "Wine not found; SporaTests will build but will not be registered with CTest.")
endif()
