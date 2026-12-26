# Build the unchanged MemTest engine and allocator adapters for ESP32-S31.
#
# Prerequisites (installed under the user's profile by our 2026-12-26 run):
#   C:\Users\<user>\esp\v6.1.1\esp-idf-v6.1.1  official ESP-IDF v6.1.1 source
#   C:\Users\<user>\esp\tools-v611             IDF tools and Python environment
# The staging directory is ASCII-only because the reference project lives under
# a non-ASCII workspace path and some IDF Python helpers mishandle that path.
param(
    [string]$Work = 'C:\Users\<user>\esp\bench-s31',
    [string]$IdfPath = 'C:\Users\<user>\esp\v6.1.1\esp-idf-v6.1.1',
    [string]$ToolsPath = 'C:\Users\<user>\esp\tools-v611'
)
$ErrorActionPreference = 'Continue'
$Root = $PSScriptRoot
$Run = Split-Path -Parent (Split-Path -Parent $Root)
$MemTest = Split-Path -Parent $Run

if (Test-Path -LiteralPath $Work) { Remove-Item -LiteralPath $Work -Recurse -Force }
New-Item -ItemType Directory -Force -Path $Work | Out-Null
Copy-Item -LiteralPath (Join-Path $MemTest 'src') -Destination (Join-Path $Work 'src') -Recurse
Copy-Item -LiteralPath (Join-Path $MemTest 'third_party') -Destination (Join-Path $Work 'third_party') -Recurse
Copy-Item -LiteralPath $Root -Destination (Join-Path $Work 's31') -Recurse

$env:IDF_PATH = $IdfPath
$env:IDF_TOOLS_PATH = $ToolsPath
$env:IDF_COMPONENT_MANAGER = '0'   # no component downloads are needed by this project
# Python 3.11 on this machine otherwise selects the legacy ANSI code page for
# stdout and ESP-IDF refuses to run because the project path contains Unicode.
$env:PYTHONUTF8 = '1'
$env:PYTHONIOENCODING = 'utf-8'
. (Join-Path $IdfPath 'export.ps1') | Out-Null

Push-Location (Join-Path $Work 's31')
try {
    # GCC 15.2.0's -fno-rtti multilib search path on this Windows install
    # contains many ".." components and exceeds the legacy path limit while
    # resolving <bits/error_constants.h>. Adding the already-installed
    # multilib's no-rtti directory by its normalized absolute path fixes the
    # lookup without changing or patching any toolchain file.
    $gccTree = Get-ChildItem -LiteralPath (Join-Path $ToolsPath 'tools\riscv32-esp-elf') -Directory |
        Where-Object { $_.Name -like 'esp-*' } | Select-Object -First 1
    $cxxCompat = [IO.Path]::GetFullPath((Join-Path $gccTree.FullName `
        'riscv32-esp-elf\riscv32-esp-elf\include\c++\15.2.0\riscv32-esp-elf\rv32imac_zicsr_zifencei_zaamo_zalrsc\ilp32\no-rtti'))
    if (-not (Test-Path -LiteralPath (Join-Path $cxxCompat 'bits\error_constants.h'))) {
        throw "RISC-V no-rtti multilib headers not found at $cxxCompat"
    }
    # ESP-IDF puts CMAKE_CXX_FLAGS into a GCC response file. Forward slashes
    # avoid backslash escaping there.
    $cxxCompat = $cxxCompat -replace '\\', '/'
    Write-Host "C++ header compatibility path: $cxxCompat"
    $output = (& python "$IdfPath\tools\idf.py" -B build -DIDF_TARGET=esp32s31 `
        "-DCMAKE_CXX_FLAGS=-isystem $cxxCompat" build 2>&1 | Out-String)
    $rc = $LASTEXITCODE
} finally {
    Pop-Location
}
$logDir = Join-Path $Run 'logs'
New-Item -ItemType Directory -Force -Path $logDir | Out-Null
$output | Set-Content -LiteralPath (Join-Path $logDir 's31_build.log') -Encoding utf8
if ($rc -ne 0) {
    Write-Host ($output.Substring([Math]::Max(0, $output.Length - 8000)))
    throw "ESP32-S31 build failed: $rc"
}

$artifacts = Join-Path $Run 'firmware\s31\artifacts'
New-Item -ItemType Directory -Force -Path $artifacts | Out-Null
$build = Join-Path $Work 's31\build'
foreach ($relative in @('bootloader\bootloader.bin', 'partition_table\partition-table.bin',
                        'mem_bench.bin', 'mem_bench.elf', 'mem_bench.map', 'flash_args')) {
    $source = Join-Path $build $relative
    if (Test-Path -LiteralPath $source) { Copy-Item -LiteralPath $source -Destination $artifacts -Force }
}
Copy-Item -LiteralPath (Join-Path $Work 's31\sdkconfig') -Destination $artifacts -Force
$merged = Join-Path $artifacts 'bench_s31_merged.bin'
Push-Location $build
try {
    & python -m esptool --chip esp32s31 merge_bin -o $merged '@flash_args' 2>&1 |
        Tee-Object -Variable mergeOutput | Out-Null
} finally {
    Pop-Location
}
if ($LASTEXITCODE -ne 0) { throw "merge_bin failed: $LASTEXITCODE`n$mergeOutput" }
Get-FileHash -Algorithm SHA256 -LiteralPath $merged |
    ForEach-Object { "$($_.Hash.ToLower())  bench_s31_merged.bin" } |
    Set-Content -LiteralPath (Join-Path $artifacts 'bench_s31_merged.sha256') -Encoding ascii
Write-Host "BUILD OK: $merged"
