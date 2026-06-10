$ErrorActionPreference = "Stop"

param(
    [string]$Configuration = "Release",
    [string]$BuildDir = "build"
)

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$ProjectRoot = Resolve-Path (Join-Path $ScriptDir "..")
$FullBuildDir = Join-Path $ProjectRoot $BuildDir

cmake -S $ProjectRoot -B $FullBuildDir
cmake --build $FullBuildDir --config $Configuration
