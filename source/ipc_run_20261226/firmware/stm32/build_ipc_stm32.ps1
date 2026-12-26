param([string]$Work = 'C:\Users\<user>\esp\ipc_build\stm32')
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$run = Split-Path -Parent (Split-Path -Parent $here)
$memtest = Split-Path -Parent $run
$common = Join-Path $run 'firmware\common'
$oldStm = Join-Path $memtest 'stm32'
$tc = 'C:\Users\<user>\.platformio\packages\toolchain-gccarmnoneeabi\bin'
$gcc = Join-Path $tc 'arm-none-eabi-gcc.exe'
$objcopy = Join-Path $tc 'arm-none-eabi-objcopy.exe'
$objdump = Join-Path $tc 'arm-none-eabi-objdump.exe'
$nm = Join-Path $tc 'arm-none-eabi-nm.exe'
$size = Join-Path $tc 'arm-none-eabi-size.exe'
New-Item -ItemType Directory -Force -Path $Work | Out-Null
$art = Join-Path $here 'artifacts'
New-Item -ItemType Directory -Force -Path $art | Out-Null
$flags = @('-mcpu=cortex-m4','-mthumb','-mfpu=fpv4-sp-d16','-mfloat-abi=hard','-O2',
           '-std=gnu11','-DNDEBUG','-ffreestanding','-fno-strict-aliasing','-DIPC_STM32',
           '-Wall','-Wextra','-Wno-unused-parameter',"-I$common","-I$oldStm")
$objs = @()
foreach ($item in @(
    @('startup.o',(Join-Path $oldStm 'startup.c')),
    @('bsp.o',(Join-Path $oldStm 'bsp.c')),
    @('syscalls.o',(Join-Path $oldStm 'syscalls.c')),
    @('ipc_kernels.o',(Join-Path $common 'ipc_kernels.c')),
    @('ipc_main.o',(Join-Path $here 'main_ipc_stm32.c'))
)) {
    $o = Join-Path $Work $item[0]
    $log = (& $gcc @flags -c $item[1] -o $o 2>&1 | Out-String)
    if ($LASTEXITCODE -ne 0) { Write-Host $log; throw "compile failed: $($item[1])" }
    $objs += $o
}
$elf = Join-Path $Work 'ipc_bench_stm32.elf'
$map = Join-Path $art 'ipc_bench_stm32.map'
$link = @('-mcpu=cortex-m4','-mthumb','-mfpu=fpv4-sp-d16','-mfloat-abi=hard',
          '-T',(Join-Path $oldStm 'stm32f407.ld'),'-Wl,--gc-sections','-Wl,--no-warn-rwx-segments',"-Wl,-Map=$map",
          '-o',$elf) + $objs + @('-lc','-lm','-lgcc')
$log = (& $gcc @link 2>&1 | Out-String)
if ($LASTEXITCODE -ne 0) { Write-Host $log; throw 'link failed' }
& $objcopy -O binary $elf (Join-Path $art 'ipc_bench_stm32.bin')
Copy-Item -LiteralPath $elf -Destination (Join-Path $art 'ipc_bench_stm32.elf') -Force
& $objdump -d $elf | Set-Content -LiteralPath (Join-Path $art 'ipc_bench_stm32.disasm.txt') -Encoding ascii
& $nm -S --size-sort $elf | Set-Content -LiteralPath (Join-Path $art 'ipc_bench_stm32.nm.txt') -Encoding ascii
& $size $elf
Write-Host "BUILT $elf"
