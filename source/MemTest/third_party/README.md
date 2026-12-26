# third_party —— 外部实现来源与改动说明

本目录只放“官方/第三方”原始实现，供统一测试台编译。除下列标注外未做任何改动。

| 目录 | 来源 | 许可证 | 本测试台的改动 |
|------|------|--------|----------------|
| `tlsf/` | ESP-IDF v5.5.6 `components/heap/tlsf`（上游为 Matthew Conte tlsf.c） | BSD-3-Clause | **1 处**：`control_construct()` 末尾把 `control->size` 向上对齐到 `ALIGN_SIZE`（标记 `[BENCH-PATCH 1]`）。原因见该处注释：64 位宿主上 `tlsf_size()` 可能不是 8 的倍数，`tlsf_create_with_pool()` 的 pool 起点会错位。32 位目标上该对齐为恒等操作。`tlsf_of` 与 `multiheap` 共用此文件。 |
| `multi_heap/` | ESP-IDF v5.5.6 `components/heap/multi_heap.c` 及其头文件 | Apache-2.0 | 无源码改动；仅新增 `mh_compat.h`（补 `MIN/MAX` 宏，ESP-IDF 里来自 soc 头文件）并以 `-include` 方式引入。 |
| `freertos/` | FreeRTOS-Kernel `portable/MemMang/heap_1.c / heap_2.c / heap_4.c / heap_5.c`（main 分支） | MIT | `heap_*.c` **无改动**；新增 `FreeRTOS.h`、`task.h`、`portable.h`、`fr_stubs.c` 四个最小垫片，提供配置宏、`HeapStats_t`、临界区空宏与 `vTaskSuspendAll/xTaskResumeAll` 空实现，使官方文件可脱离完整内核编译。同一份 `heap_N.c` 按 `configTOTAL_HEAP_SIZE` 编译多份（64K/192K/1M），用 `-D` 给每个 `pvPort*` 符号加前缀。 |
| `rtthread/` | RT-Thread `src/mem.c` | Apache-2.0 | 见该目录说明（垫片同 FreeRTOS 思路）。 |
| `mimalloc/` | microsoft/mimalloc（master 快照） | MIT | 无改动（仅作通用目的分配器参照组）。 |
