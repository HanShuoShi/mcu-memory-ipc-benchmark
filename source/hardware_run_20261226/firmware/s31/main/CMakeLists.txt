# ESP32-S31 测试台组件：复用工作区公共引擎、实现和 FreeRTOS/RT-Thread 适配器。
set(BENCH_ROOT "${CMAKE_CURRENT_LIST_DIR}/../..")

idf_component_register(
    SRCS
        "main_target.c"
        "port_esp32.c"
        "${BENCH_ROOT}/src/bench_core.c"
        "${BENCH_ROOT}/src/adapters.c"
        "${BENCH_ROOT}/src/ws_impl/Memory.c"
        "${BENCH_ROOT}/src/ws_impl/Chain_Management.c"
        "${BENCH_ROOT}/src/ws_impl/RB_Tree_Memory.c"
        "${BENCH_ROOT}/src/ws_impl/Segregated_Memory.c"
        "${BENCH_ROOT}/src/ws_impl/Half_Fit.c"
        "${BENCH_ROOT}/src/ws_impl/Buddy_Memory.c"
        "${BENCH_ROOT}/src/ws_impl/Slab_Cache.c"
        "${BENCH_ROOT}/src/ws_impl/Mem_Manager.c"
        "${BENCH_ROOT}/src/ws_impl/TLSF_malloc.c"
        "${BENCH_ROOT}/src/ws_impl/TLSF_malloc_V2.c"
        "${BENCH_ROOT}/src/ws_impl/RTThread_Mem.c"
        "${BENCH_ROOT}/src/ops_bitmap.c"
        "${BENCH_ROOT}/src/ops_chain.c"
        "${BENCH_ROOT}/src/ops_rbtree.c"
        "${BENCH_ROOT}/src/ops_seg.c"
        "${BENCH_ROOT}/src/ops_halfit.c"
        "${BENCH_ROOT}/src/ops_memsuite.c"
        "${BENCH_ROOT}/src/ops_buddy.c"
        "${BENCH_ROOT}/src/ws_buddy.c"
        "${BENCH_ROOT}/src/ops_tlsf_v1.c"
        "${BENCH_ROOT}/src/ops_tlsf_v2.c"
        "${BENCH_ROOT}/src/ops_rtthread_ws.c"
        "${BENCH_ROOT}/src/ops_tlsf_of.c"
        "${BENCH_ROOT}/src/ops_multiheap.c"
        "${BENCH_ROOT}/src/ops_libc.c"
        "${BENCH_ROOT}/src/ops_stub_target.c"
        "${BENCH_ROOT}/third_party/freertos/fr_stubs.c"
        "${BENCH_ROOT}/third_party/freertos/heap_4.c"
        "${BENCH_ROOT}/third_party/freertos/heap_5.c"
        "${BENCH_ROOT}/src/ops_freertos.c"
        "fr4_heap.c"
        "${BENCH_ROOT}/third_party/tlsf/tlsf.c"
        "${BENCH_ROOT}/third_party/multi_heap/multi_heap.c"
        "${BENCH_ROOT}/third_party/rtthread/mem.c"
        "${BENCH_ROOT}/src/rt_port_stub.c"
        "${BENCH_ROOT}/src/ops_rtthread_of.c"
    INCLUDE_DIRS
        "."
        "${BENCH_ROOT}/src"
        "${BENCH_ROOT}/src/ws_impl"
        "${BENCH_ROOT}/third_party/tlsf"
        "${BENCH_ROOT}/third_party/multi_heap"
        "${BENCH_ROOT}/third_party/rtthread"
        "${BENCH_ROOT}/third_party/rtthread/shim"
        "${BENCH_ROOT}/third_party/freertos"
)

# 与原 ESP32-S3/STM32 目标板一致：迭代次数 25%，并保留逐次固定种子的重复取优。
target_compile_definitions(${COMPONENT_LIB} PRIVATE BENCH_SCALE_PCT=25)
# GCC 15 / ESP-IDF v6.1.1 默认把部分旧代码的警告升级为错误（例如参考
# 分配器的显式指针扩宽、Bench_Ops 末尾的可选回调省略初始化）。只对测试台
# 组件关闭“警告即错误”，仍保留警告输出；不改参考分配器源码或算法。
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error)

set(REN "${BENCH_ROOT}/src/renames")

set_source_files_properties("${BENCH_ROOT}/src/ws_impl/Memory.c" "${BENCH_ROOT}/src/ops_bitmap.c"
    PROPERTIES COMPILE_OPTIONS "-include;${REN}/ren_bitmap.h")
set_source_files_properties("${BENCH_ROOT}/src/ws_impl/Chain_Management.c" "${BENCH_ROOT}/src/ops_chain.c"
    PROPERTIES COMPILE_OPTIONS "-include;${REN}/ren_chain.h")
set_source_files_properties("${BENCH_ROOT}/src/ws_impl/RB_Tree_Memory.c" "${BENCH_ROOT}/src/ops_rbtree.c"
    PROPERTIES COMPILE_OPTIONS "-include;${REN}/ren_rbt.h")
set_source_files_properties("${BENCH_ROOT}/src/ws_impl/Segregated_Memory.c" "${BENCH_ROOT}/src/ops_seg.c"
    PROPERTIES COMPILE_OPTIONS "-include;${REN}/ren_seg.h")
set_source_files_properties("${BENCH_ROOT}/src/ws_impl/Half_Fit.c" "${BENCH_ROOT}/src/ops_halfit.c"
    PROPERTIES COMPILE_OPTIONS "-include;${REN}/ren_hf.h")
set_source_files_properties("${BENCH_ROOT}/src/ws_impl/Buddy_Memory.c" "${BENCH_ROOT}/src/ws_impl/Slab_Cache.c"
    "${BENCH_ROOT}/src/ws_impl/Mem_Manager.c" "${BENCH_ROOT}/src/ops_memsuite.c"
    PROPERTIES COMPILE_OPTIONS "-include;${REN}/ren_ms.h")
set_source_files_properties("${BENCH_ROOT}/src/ops_buddy.c" "${BENCH_ROOT}/src/ws_buddy.c"
    PROPERTIES COMPILE_OPTIONS "-include;${REN}/ren_buddy.h")
set_source_files_properties("${BENCH_ROOT}/src/ws_impl/TLSF_malloc.c" "${BENCH_ROOT}/src/ops_tlsf_v1.c"
    PROPERTIES COMPILE_OPTIONS "-include;${REN}/ren_tlsf1.h;-include;string.h")
set_source_files_properties("${BENCH_ROOT}/src/ws_impl/TLSF_malloc_V2.c" "${BENCH_ROOT}/src/ops_tlsf_v2.c"
    PROPERTIES COMPILE_OPTIONS "-include;${REN}/ren_tlsf2.h;-include;string.h")
set_source_files_properties("${BENCH_ROOT}/src/ws_impl/RTThread_Mem.c" "${BENCH_ROOT}/src/ops_rtthread_ws.c"
    PROPERTIES COMPILE_OPTIONS "-include;${REN}/ren_rtt_ws.h")
set_source_files_properties("${BENCH_ROOT}/third_party/multi_heap/multi_heap.c"
    PROPERTIES COMPILE_OPTIONS "-include;${BENCH_ROOT}/third_party/multi_heap/mh_compat.h")
set_source_files_properties("${BENCH_ROOT}/third_party/rtthread/mem.c" "${BENCH_ROOT}/src/rt_port_stub.c"
    "${BENCH_ROOT}/src/ops_rtthread_of.c"
    PROPERTIES COMPILE_OPTIONS "-w")

# ESP-IDF v6.1.1 includes a ROM-patching heap object that exports
# tlsf_find_containing_block. The benchmark's self-contained official TLSF
# snapshot has a same-named helper. Rename only our snapshot's helper so the
# two implementations can coexist in one image; allocation behavior is unchanged.
set_source_files_properties("${BENCH_ROOT}/third_party/tlsf/tlsf.c"
    PROPERTIES COMPILE_DEFINITIONS "tlsf_find_containing_block=bench_official_tlsf_find_containing_block")

# FreeRTOS heap_4（64K 静态堆，应用分配）/ heap_5（运行时多区注册）：符号改名避免与 IDF 原生堆冲突
set(FR_RENAMES
    "pvPortMalloc" "vPortFree" "pvPortCalloc" "xPortGetFreeHeapSize"
    "xPortGetMinimumEverFreeHeapSize" "vPortGetHeapStats" "vPortInitialiseBlocks"
    "vPortHeapResetState" "xPortResetHeapMinimumEverFreeHeapSize" "vPortDefineHeapRegions")
set(FR4_OPTS "-DconfigTOTAL_HEAP_SIZE=65536" "-DconfigAPPLICATION_ALLOCATED_HEAP=1")
foreach(S ${FR_RENAMES})
    list(APPEND FR4_OPTS "-D${S}=fr4_64_${S}")
endforeach()
set_source_files_properties("${BENCH_ROOT}/third_party/freertos/heap_4.c"
    PROPERTIES COMPILE_OPTIONS "${FR4_OPTS}")

set(FR5_OPTS "-DconfigTOTAL_HEAP_SIZE=65536")
foreach(S ${FR_RENAMES})
    list(APPEND FR5_OPTS "-D${S}=fr5_${S}")
endforeach()
set_source_files_properties("${BENCH_ROOT}/third_party/freertos/heap_5.c"
    PROPERTIES COMPILE_OPTIONS "${FR5_OPTS}")
