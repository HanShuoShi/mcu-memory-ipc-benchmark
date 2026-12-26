# build_stm32.ps1 - build bare-metal STM32F407 firmware (same bench suite as host/ESP32)
param(
  [string]$MainFile = 'main_stm32.c',
  [string[]]$Extra = @(),
  [string]$OutName = 'mem_bench_stm32',
  [int]$Batch = -1,
  [int]$Round = 2
)
$ErrorActionPreference = 'Stop'
$Stm  = $PSScriptRoot
$Root = Split-Path -Parent $Stm
$Src  = Join-Path $Root 'src'
$Ws   = Join-Path $Src  'ws_impl'
$Ren  = Join-Path $Src  'renames'
$Third= Join-Path $Root 'third_party'
$Bld  = Join-Path $Root 'build\stm32'
New-Item -ItemType Directory -Force $Bld | Out-Null
$TmpD = Join-Path $Bld '_tmp'
New-Item -ItemType Directory -Force $TmpD | Out-Null
$env:TMP = $TmpD
$env:TEMP = $TmpD

$TC = 'C:\Users\<user>\.platformio\packages\toolchain-gccarmnoneeabi\bin'
$GCC = Join-Path $TC 'arm-none-eabi-gcc.exe'
$OBJCOPY = Join-Path $TC 'arm-none-eabi-objcopy.exe'
$SIZE = Join-Path $TC 'arm-none-eabi-size.exe'
if (-not (Test-Path $GCC)) { throw "arm gcc not found: $GCC" }

$CF = @('-mcpu=cortex-m4','-mthumb','-mfpu=fpv4-sp-d16','-mfloat-abi=hard','-O2',
        '-std=gnu11','-DNDEBUG','-fcommon','-fno-strict-aliasing','-ffreestanding',
        '-DBENCH_SCALE_PCT=25','-DBENCH_LAT_SAMPLES=1024',
        '-Wall','-Wno-unused-parameter','-Wno-unused-function','-Wno-sign-compare',
        '-Wno-missing-field-initializers','-Wno-unused-variable',
        "-I$Src","-I$Ws","-I$Stm","-I$Third\tlsf","-I$Third\multi_heap","-I$Third\rtthread","-I$Third\rtthread\shim",
        '-include','string.h','-include','stdlib.h')

$script:objs = @()
function CC([string]$out, [string]$source, [string[]]$extra) {
  $o = Join-Path $Bld $out
  Write-Host "  cc $out"
  $ErrorActionPreference = 'Continue'
  $log = (& $GCC @CF @extra -c $source -o $o 2>&1 | Out-String)
  $rc = $LASTEXITCODE
  $ErrorActionPreference = 'Stop'
  if ($rc -ne 0) { Write-Host ($log -replace [char]13,''); throw "compile failed: $source" }
  $script:objs += $o
}

Write-Host '== board / port =='
CC 'startup.o'  (Join-Path $Stm 'startup.c')  @()
CC 'bsp.o'      (Join-Path $Stm 'bsp.c')      @()
CC 'syscalls.o' (Join-Path $Stm 'syscalls.c') @()
$mainDefs = @()
if ($Batch -ge 0) { $mainDefs += "-DFSMC_BATCH=$Batch" }
if ($Batch -ge 0) { $mainDefs += "-DSTM_BATCH=$Batch" }
$mainDefs += "-DFSMC_ROUND=$Round"
CC 'main.o'     (Join-Path $Stm $MainFile) $mainDefs
foreach ($e in $Extra) {
  $o = [IO.Path]::GetFileNameWithoutExtension($e) + '.o'
  CC $o (Join-Path $Stm $e) @()
}
CC 'port.o'     (Join-Path $Src 'port_stm32.c') @()
CC 'bench_core.o' (Join-Path $Src 'bench_core.c') @()
CC 'adapters.o'   (Join-Path $Src 'adapters.c')   @()
CC 'ops_stub_target.o' (Join-Path $Src 'ops_stub_target.c') @()

Write-Host '== workspace implementations =='
CC 'bitmap.o'     (Join-Path $Ws 'Memory.c')            @('-include', (Join-Path $Ren 'ren_bitmap.h'))
CC 'ops_bitmap.o' (Join-Path $Src 'ops_bitmap.c')       @('-include', (Join-Path $Ren 'ren_bitmap.h'))
CC 'chain.o'      (Join-Path $Ws 'Chain_Management.c')  @('-include', (Join-Path $Ren 'ren_chain.h'))
CC 'ops_chain.o'  (Join-Path $Src 'ops_chain.c')        @('-include', (Join-Path $Ren 'ren_chain.h'))
CC 'rbtree.o'     (Join-Path $Ws 'RB_Tree_Memory.c')    @('-include', (Join-Path $Ren 'ren_rbt.h'))
CC 'ops_rbtree.o' (Join-Path $Src 'ops_rbtree.c')       @('-include', (Join-Path $Ren 'ren_rbt.h'))
CC 'seg.o'        (Join-Path $Ws 'Segregated_Memory.c') @('-include', (Join-Path $Ren 'ren_seg.h'))
CC 'ops_seg.o'    (Join-Path $Src 'ops_seg.c')          @('-include', (Join-Path $Ren 'ren_seg.h'))
CC 'halfit.o'     (Join-Path $Ws 'Half_Fit.c')          @('-include', (Join-Path $Ren 'ren_hf.h'))
CC 'ops_halfit.o' (Join-Path $Src 'ops_halfit.c')       @('-include', (Join-Path $Ren 'ren_hf.h'))
CC 'buddy_ms.o'   (Join-Path $Ws 'Buddy_Memory.c')      @('-include', (Join-Path $Ren 'ren_ms.h'))
CC 'slab_ms.o'    (Join-Path $Ws 'Slab_Cache.c')        @('-include', (Join-Path $Ren 'ren_ms.h'))
CC 'mem_ms.o'     (Join-Path $Ws 'Mem_Manager.c')       @('-include', (Join-Path $Ren 'ren_ms.h'))
CC 'ops_memsuite.o' (Join-Path $Src 'ops_memsuite.c')   @('-include', (Join-Path $Ren 'ren_ms.h'))
CC 'ws_buddy.o'   (Join-Path $Src 'ws_buddy.c')         @('-include', (Join-Path $Ren 'ren_buddy.h'))
CC 'ops_buddy.o'  (Join-Path $Src 'ops_buddy.c')        @('-include', (Join-Path $Ren 'ren_buddy.h'))
CC 'tlsf1.o'      (Join-Path $Ws 'TLSF_malloc.c')       @('-include', (Join-Path $Ren 'ren_tlsf1.h'))
CC 'ops_tlsf_v1.o' (Join-Path $Src 'ops_tlsf_v1.c')     @('-include', (Join-Path $Ren 'ren_tlsf1.h'))
CC 'tlsf2.o'      (Join-Path $Ws 'TLSF_malloc_V2.c')    @('-include', (Join-Path $Ren 'ren_tlsf2.h'))
CC 'ops_tlsf_v2.o' (Join-Path $Src 'ops_tlsf_v2.c')     @('-include', (Join-Path $Ren 'ren_tlsf2.h'))
CC 'rtthread_ws.o' (Join-Path $Ws 'RTThread_Mem.c')     @('-include', (Join-Path $Ren 'ren_rtt_ws.h'))
CC 'ops_rtthread_ws.o' (Join-Path $Src 'ops_rtthread_ws.c') @('-include', (Join-Path $Ren 'ren_rtt_ws.h'))
CC 'ops_libc.o'   (Join-Path $Src 'ops_libc.c')         @()

Write-Host '== official =='
CC 'tlsf_of.o'    (Join-Path $Third 'tlsf\tlsf.c')      @()
CC 'ops_tlsf_of.o' (Join-Path $Src 'ops_tlsf_of.c')     @()
CC 'multiheap.o'  (Join-Path $Third 'multi_heap\multi_heap.c') @('-include', (Join-Path $Third 'multi_heap\mh_compat.h'))
CC 'ops_multiheap.o' (Join-Path $Src 'ops_multiheap.c') @()
CC 'rt_mem.o'     (Join-Path $Third 'rtthread\mem.c')   @('-w')
CC 'rt_stub.o'    (Join-Path $Src 'rt_port_stub.c')     @('-w')
CC 'ops_rtthread_of.o' (Join-Path $Src 'ops_rtthread_of.c') @('-w')

Write-Host '== freertos heap_4/5（片内仅放 64K 静态堆变体） =='
CC 'fr_stubs.o'   (Join-Path $Third 'freertos\fr_stubs.c') @()
$frSyms = @('pvPortMalloc','vPortFree','pvPortCalloc','xPortGetFreeHeapSize',
            'xPortGetMinimumEverFreeHeapSize','vPortGetHeapStats','vPortInitialiseBlocks',
            'vPortHeapResetState','xPortResetHeapMinimumEverFreeHeapSize','vPortDefineHeapRegions')
$fr4defs = @('-DconfigTOTAL_HEAP_SIZE=65536', '-DconfigAPPLICATION_ALLOCATED_HEAP=1')
foreach ($s in $frSyms) { $fr4defs += "-D$($s)=fr4_64_$($s)" }
CC 'fr4_64.o' (Join-Path $Third 'freertos\heap_4.c') $fr4defs
CC 'fr4_heap.o' (Join-Path $Stm 'fr4_heap.c') @()
$fr5defs = @('-DconfigTOTAL_HEAP_SIZE=65536')
foreach ($s in $frSyms) { $fr5defs += "-D$($s)=fr5_$($s)" }
CC 'fr5.o' (Join-Path $Third 'freertos\heap_5.c') $fr5defs
CC 'ops_freertos.o' (Join-Path $Src 'ops_freertos.c') @()

Write-Host '== link =='
$elf = Join-Path $Bld ($OutName + '.elf')
$map = Join-Path $Bld ($OutName + '.map')
$linkArgs = @('-mcpu=cortex-m4','-mthumb','-mfpu=fpv4-sp-d16','-mfloat-abi=hard',
              '-T', (Join-Path $Stm 'stm32f407.ld'), '-Wl,--gc-sections',
              "-Wl,-Map=$map", '-o', $elf) + $script:objs + @('-lc','-lm','-lgcc')
$ErrorActionPreference = 'Continue'
$log = (& $GCC @linkArgs 2>&1 | Out-String)
$rc = $LASTEXITCODE
$ErrorActionPreference = 'Stop'
if ($rc -ne 0) { Write-Host ($log -replace [char]13,''); throw 'link failed' }

& $OBJCOPY -O binary $elf (Join-Path $Bld ($OutName + '.bin'))
& $SIZE $elf | Out-String
Write-Host "ELF -> $elf"
