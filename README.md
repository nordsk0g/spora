# Spora

A lightweight log viewer for tracing service logs.

## Build with Visual Studio

```powershell
.\scripts\build.ps1
```

Run:

```powershell
.\build\Release\Spora.exe
```

To choose a configuration or build directory:

```powershell
.\scripts\build.ps1 -Configuration Debug -BuildDir build-debug
```

## Build with MinGW

```powershell
cmake -S . -B build -G "MinGW Makefiles"
cmake --build build
```

Run:

```powershell
.\build\Spora.exe
```

## Build on Linux and run with Wine

Install CMake, MinGW-w64, Wine, and Wine Mono.

Ubuntu/Debian:

```bash
sudo apt update
sudo apt install cmake mingw-w64 wine wine-mono
```

Fedora:

```bash
sudo dnf install cmake mingw64-gcc-c++ wine wine-mono
```

Arch Linux:

```bash
sudo pacman -S cmake mingw-w64-gcc wine wine-mono
```

Create a CMake toolchain file:

```bash
cmake -E echo "set(CMAKE_SYSTEM_NAME Windows)" > mingw-w64-toolchain.cmake
cmake -E echo "set(CMAKE_C_COMPILER x86_64-w64-mingw32-gcc)" >> mingw-w64-toolchain.cmake
cmake -E echo "set(CMAKE_CXX_COMPILER x86_64-w64-mingw32-g++)" >> mingw-w64-toolchain.cmake
cmake -E echo "set(CMAKE_RC_COMPILER x86_64-w64-mingw32-windres)" >> mingw-w64-toolchain.cmake
```

Build the Windows executable:

```bash
./scripts/build.sh
```

Or run the CMake commands directly:

```bash
cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=mingw-w64-toolchain.cmake
cmake --build build
```

The CMake project statically links the MinGW runtime for Linux builds, so Wine
does not need separate `libgcc_s_seh-1.dll` or `libstdc++-6.dll` files next to
the executable.

Run it with Wine:

```bash
wine build/Spora.exe
```

If Wine reports that Wine Mono is missing, install it with your package
manager or accept Wine's prompt to install it. This application is native C++
and does not use .NET, but Wine may still request Wine Mono while initializing
or updating the Wine prefix.

You can also initialize a local project-specific Wine prefix before running:

```bash
WINEPREFIX="$PWD/.wine-spora" wineboot -u
WINEPREFIX="$PWD/.wine-spora" wine build/Spora.exe
```
