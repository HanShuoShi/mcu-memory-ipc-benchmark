param([Parameter(Mandatory=$true)][ValidateSet('s3','s31')][string]$Target)
$ErrorActionPreference = 'Continue'
$here = $PSScriptRoot
$run = Split-Path -Parent (Split-Path -Parent $here)
$work = Join-Path 'C:\Users\<user>\esp\ipc_build' $Target
if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force }
$fw = Join-Path $work 'firmware'
New-Item -ItemType Directory -Force -Path $fw | Out-Null
Copy-Item -LiteralPath (Join-Path $run 'firmware\common') -Destination (Join-Path $fw 'common') -Recurse
Copy-Item -LiteralPath $here -Destination (Join-Path $fw 'esp32') -Recurse
$app = Join-Path $fw 'esp32'
Copy-Item -LiteralPath (Join-Path $here "sdkconfig.defaults.$Target") -Destination (Join-Path $app 'sdkconfig.defaults') -Force
$env:IDF_COMPONENT_MANAGER = '0'
$env:PYTHONUTF8 = '1'
$env:PYTHONIOENCODING = 'utf-8'
if ($Target -eq 's3') {
    . 'C:\espb\idf_env.ps1'
    $idf = 'D:\ESP32\v5.5.6\esp-idf'
    $python = 'C:\Espressif\tools\python\v5.5.6\venv\Scripts\python.exe'
    $idftarget = 'esp32s3'
} else {
    $idf = 'C:\Users\<user>\esp\v6.1.1\esp-idf-v6.1.1'
    $env:IDF_PATH = $idf
    $env:IDF_TOOLS_PATH = 'C:\Users\<user>\esp\tools-v611'
    $python = 'C:\Users\<user>\esp\tools-v611\python_env\idf6.1_py3.11_env\Scripts\python.exe'
    $idftarget = 'esp32s31'
    $env:PATH = 'C:\Espressif\tools\python;C:\Espressif\tools\python\v5.5.6\venv\Scripts;' + $env:PATH
    . (Join-Path $idf 'export.ps1') | Out-Null
}
Push-Location $app
$argsToIdf = @("$idf\tools\idf.py",'-B','build',"-DIDF_TARGET=$idftarget","-DSDKCONFIG_DEFAULTS=$($app)\sdkconfig.defaults")
if ($Target -eq 's31') {
    # Same installed-GCC no-rtti header-path compatibility flag as the memory run.
    $hdr = 'C:/Users/<user>/esp/tools-v611/tools/riscv32-esp-elf/esp-15.2.0_20251204/riscv32-esp-elf/riscv32-esp-elf/include/c++/15.2.0/riscv32-esp-elf/rv32imac_zicsr_zifencei_zaamo_zalrsc/ilp32/no-rtti'
    $argsToIdf += "-DCMAKE_CXX_FLAGS=-isystem $hdr"
}
$argsToIdf += 'build'
$output = (& $python @argsToIdf 2>&1 | Out-String)
$rc = $LASTEXITCODE
Pop-Location
$logDir = Join-Path $run 'logs'
New-Item -ItemType Directory -Force -Path $logDir | Out-Null
$output | Set-Content -LiteralPath (Join-Path $logDir "build_$Target.log") -Encoding utf8
if ($rc -ne 0) {
    Write-Host $output.Substring([Math]::Max(0,$output.Length-9000))
    exit $rc
}
$build = Join-Path $app 'build'
$art = Join-Path $here "artifacts\$Target"
New-Item -ItemType Directory -Force -Path $art | Out-Null
foreach ($rel in @('ipc_bench.bin','ipc_bench.elf','ipc_bench.map','bootloader\bootloader.bin','partition_table\partition-table.bin','flash_args')) {
    Copy-Item -LiteralPath (Join-Path $build $rel) -Destination $art -Force
}
Copy-Item -LiteralPath (Join-Path $app 'sdkconfig') -Destination $art -Force
Push-Location $build
$merged = Join-Path $art "ipc_$Target`_merged.bin"
$mout = (& $python -m esptool --chip $idftarget merge_bin -o $merged '@flash_args' 2>&1 | Out-String)
$mrc = $LASTEXITCODE
Pop-Location
if ($mrc -ne 0) { Write-Host $mout; exit $mrc }
Write-Host "BUILD_OK $Target $merged"
