# 四类测试补充：性能、压力、稳定性、实战项目场景

> 2026-12-27 补充整理。数据来自本仓库 2026-12-26 的 v1.0.0 快照和它与 2026-12-22 的既有样本；本次**没有新增上板测量**，只把已有 JSONL 按四类测试重新汇总，并新增了 `scenario_*` 汇总 CSV。测试条件、时钟和环境边界见 [REPRODUCE.md](../REPRODUCE.md)。

## 0. 四类测试一览

| 类别 | 回答的问题 | 用例与规模 | 主要指标 | 数据 |
|---|---|---|---|---|
| 性能测试 | 多快、尾部多慢 | 100,000 次随机混负载；16–1024 B 固定尺寸；p99 延迟分布；5 组 IPC 内核 | µs/op、ns/对、p99 µs、IPC | [memory_summary.csv](../results/memory_summary.csv)、[ipc_summary.csv](../results/ipc_summary.csv) |
| 压力测试 | 过载下是否报失败、是否损坏数据 | `stress`：375,000 次操作，8–4096 B；加 9 个 TTL 场景 | `stress_fail_ppm`、`corrupt`、TTL 失败 ppm | [data/memory](../data/memory/)、本文件 §2 |
| 稳定性测试 | 连续运行是否变慢或泄漏，结果是否可重复 | 6 个窗口 × 30,000 次操作；重复采集对比 | `drift_x100`、`end_leak`、重复性差异 | 本文件 §3 |
| 实战项目测试 | 在接近实际业务的分配时序下表现如何 | `MemTest` 的 9 个 `scenario_*` 应用场景模拟 | 场景延迟 ns/op、失败率 ppm | [scenario_summary.csv](../results/scenario_summary.csv)、[scenario_breakdown.csv](../results/scenario_breakdown.csv) |

**口径提醒**：表中的“实战项目测试”指仓库 `bench_core.c` 里已有的 9 个 `scenario_*` 应用场景模拟（TTL 驱动的随机申请/释放/重分配）。它们是**模拟真实业务负载**，不是把某个完整工程（如音频播放器、Web 服务器）端到端跑到三块板上的结果。仓库目前没有后者，本文件也不把它冒充为后者。

## 1. 性能测试

### 1.1 内存分配器吞吐与尾延迟（64 KB arena）

主样本：S31 320 MHz 新测；S3 160 MHz 历史样本；STM32F407 168 MHz 新测。混合负载是 100,000 次操作，50% 申请、30% 释放、20% 重分配，尺寸 16–2048 B；固定 32 B 是“一申请 + 一释放”一对；p99 为单次操作采样分布的 99 分位。

**混合负载，µs/op（越小越好）**

| 实现 | ESP32-S31 | ESP32-S3（12-22 旧样本） | STM32F407 |
|---|---:|---:|---:|
| TLSF v2 | **1.79** | **4.64** | 5.51 |
| 官方 TLSF | 2.63 | 4.80 | 5.42 |
| RT-Thread 官方 smem | 1.89 | 4.61 | 5.23 |
| ESP-IDF multi_heap | 3.17 | 5.29 | 6.10 |
| FreeRTOS heap_4 | 3.18 | 7.45 | 片内未参评 |
| FreeRTOS heap_5 | 3.17 | 7.94 | **4.81** |

**p99 µs / 固定 32 B ns 每对**

| 实现 | ESP32-S31 | ESP32-S3 | STM32F407 |
|---|---|---|---|
| TLSF v2 | 2.72 / 982 | 6.06 / 2880 | 6.88 / 2859 |
| 官方 TLSF | 4.21 / 2256 | 5.90 / 3403 | 6.35 / 3058 |
| RT-Thread 官方 smem | 4.40 / **549** | 8.57 / 1456 | 10.58 / 1538 |
| ESP-IDF multi_heap | 5.00 / 3294 | 6.61 / 4337 | 7.13 / 3733 |
| FreeRTOS heap_4 | 5.40 / 3058 | 12.17 / 7075 | — |
| FreeRTOS heap_5 | 5.40 / 3022 | 12.41 / 7012 | 7.08 / **1272** |

按周期粗略归一化（用各平台运行频率把时间换回周期）：TLSF v2 混负载在 S31 上约 572 cycles/op、S3 约 743 cycles/op、F407 约 926 cycles/op。该换算由本文件根据原始 ns 值和频率计算，不在原始记录字段中；三平台 ISA、编译器版本和指令条数不同，只能作参考。

结果摘要：

- S31 上 TLSF v2 混负载最快、p99 也处于第一梯队；官方 TLSF / multi_heap 的容量和碎片更好，但混负载慢约 47% / 77%。
- RT-Thread 官方 smem 在 S31 上固定 32 B 最快（549 ns/对）；在 STM32F407 上则是 FreeRTOS heap_5 领先混负载（4.81 µs/op）与固定 32 B（1272 ns/对）。
- S31 上 TLSF v2 快过官方 TLSF（1.79 对 2.63 µs/op），在 F407 上反而官方 TLSF 略快（5.42 对 5.51 µs/op），说明“哪套实现最快”会随平台/编译器变。
- 完整的大池（S31 1 MiB PSRAM 子池）与吞吐、p99、压力数据见 [memory_benchmark_original.md](memory_benchmark_original.md)。

### 1.2 标量 IPC 性能

五组手写汇编循环在热 IRAM/SRAM 上运行，用各平台硬件周期计数器测 9 次（20000 次循环/次），IPC = 指令数 / 周期数。结果见 [ipc_summary.csv](../results/ipc_summary.csv)：

| IPC | ALU 依赖 | ALU 独立 | 乘法依赖 | 乘法独立 | 依赖加载 |
|---|---:|---:|---:|---:|---:|
| STM32F407VET6 | 0.818 | 0.818 | 0.474 | 0.474 | 0.500 |
| ESP32-S3 | 0.857 | 0.857 | 0.500 | 0.900 | 0.500 |
| ESP32-S31 | 1.000 | 1.000 | 0.545 | 1.000 | 0.588 |

注意：S3 的 IPC 固件跑在 240 MHz，而 S3 内存历史样本 meta 为 160 MHz，不可混为同一频率口径。IPC 是每周期指令流速率，不是业务性能；S31 的三项第一仅限这组标量微基准。详细计数方法和反汇编审计见 [ipc_benchmark_original.md](ipc_benchmark_original.md)。

## 2. 压力测试

### 2.1 随机过载 `stress`

源实现在 [bench_core.c](../source/MemTest/src/bench_core.c) 的 `case_stress`：1500000 次 × 25% 缩放 = **375,000 次操作**；50% 分配、35% 释放、15% 重分配，随机尺寸 **8–4096 B**。`verify=1` 开启首尾标记、数据与重叠检查，`corrupt` 记录检测到的损坏；`pass` 仅在 `corrupt==0` 时为 1。

`stress_fail_ppm` = 过载压力中分配/重分配失败的 ppm，**不是损坏率**；这个压力是故意超过容量运行的。

| 实现 | ESP32-S31 | ESP32-S3 | STM32F407 |
|---|---:|---:|---:|
| TLSF v2 | 48 | 48 | 32 |
| 官方 TLSF | 10 | 10 | 16 |
| ESP-IDF multi_heap | 8 | 24 | 16 |
| RT-Thread 官方 smem | 16 | 16 | 10 |
| FreeRTOS heap_4 | **5** | **5** | — |
| FreeRTOS heap_5 | 8 | **5** | 8 |
| Half-Fit | 1,112,632 | 741,754 | 1,112,632 |
| Slab+伙伴套件（memsuite） | 216,962 | 650,888 | 650,888 |

- 64 KB 主样本中，所有实现的 `stress_corrupt` 都是 **0**（见 [memory_summary.csv](../results/memory_summary.csv) 的 `stress_corrupt` 列）。
- FreeRTOS heap_4/5 的过载失败率通常最低（5–8 ppm）；TLSF v2 的速度最好，但过载失败率 32–48 ppm，比官方 TLSF 的 10–16 ppm 高，这是“快”与“在极限下少失败”的取舍。
- Half-Fit 和 Slab+伙伴套件在这 64 KB 压力下失败率高达六位数 ppm，不能当通用堆。

### 2.2 九个 TTL 场景的过载失败率

`scenario_*` 都带 TTL（到期后强制释放）和活动槽上限；同一实现中，三平台的失败率一致（例如 TLSF v2 都是 8477 ppm），因为失败由确定性工作负载与分配器语义决定，与 CPU 快慢无关。下表的失败 ppm 为 S31/S3/F407 三平台相同值（每平台 9 个场景合计 2,320,000 次操作）：

| 实现 | 9 场景失败 ppm |
|---|---:|
| FreeRTOS heap_4 / heap_5 | **7,751** |
| RT-Thread 官方 smem | 8,061 |
| TLSF v2 | 8,477 |
| chain | 8,765 |
| 官方 TLSF | 8,998 |
| ESP-IDF multi_heap | 9,076 |
| seg | 9,432 |
| RT-Thread 移植版 | 9,469 |
| bitmap | 10,071 |
| Slab+伙伴套件 | 219,115 |
| Half-Fit | 574,624 |
| newlib libc（仅参照） | 0（不受固定 arena 约束，不可比） |

完整逐项见 [results/scenario_summary.csv](../results/scenario_summary.csv)。这些是“分配失败率”，不代表内存损坏；压力 `corrupt` 检查均为 0。

## 3. 稳定性测试

### 3.1 六窗口漂移与归还检查

`case_stability` 对每个实现连续运行 **6 个窗口，每窗口 30,000 次操作**（原 120000 × 25% 缩放；6 × 30000 = 180,000 次），随机 16–2048 B，50% 申请 / 30% 释放 / 20% 重分配。

- `drift_x100` = 最后窗口耗时 / 首窗口耗时 × 100：**0.98–1.00**（即耗时变化约 ±2%）。
- `end_leak` = 末窗口结束后可用字节相对开始的下降量（只对有 `avail()` 的实现有效）：全部固定 arena 实现为 **0**。
- 这覆盖 S31 12 个固定 arena 实现、S3 12 个、STM32F407 13 个；newlib libc 没有 `avail()`，不参与泄漏口径，也不受固定 arena 约束。
- 这是短时确定性稳定性测试，不是数小时老化；不能据此证明任何实现“永不泄漏”。

### 3.2 重复采集与复现

- **STM32F407**：A/B 两批重新上板采集（共 406 条结果记录），14 个实现的混负载耗时与 2026-12-22 原记录最大相对差仅 **0.00021%**，p99、32B 装填率、碎片回收字节逐项相同。这验证了该板结果高度可重复。
- **ESP32-S31**：第一轮完整。第二轮同固件采集时，前 8 个实现的混负载与第一轮相差 **−0.30%～+0.19%**，32B 装填率和碎片字节逐项相同；但运行到工程内 RT-Thread 移植版时在 `scenario_proto` 后停滞超过 5 分钟，只完成该作业 21/29 条，因此第二轮只作未完成前缀保存，不计入主排名（[s31_fresh_2_partial.jsonl](../data/memory/s31_fresh_2_partial.jsonl)）。停滞原因未归因于具体分配器缺陷，也可能是复位/串口链路；随后 COM3 与 COM4 都出现 Windows 串口错误 31。
- **ESP32-S3**：内存使用 2026-12-22 历史完整样本；本轮（12-26）未成功重烧，因此没有 S3 内存第二轮重复性证据；IPC 是本轮新测。
- 参考：[memory_benchmark_original.md §4–5](memory_benchmark_original.md)。

## 4. 实战项目测试（应用场景模拟）

### 4.1 九个场景与负载参数

实现位于 [bench_core.c](../source/MemTest/src/bench_core.c) 的 `k_scenarios[]`；它们模拟常见嵌入式业务的对象大小分布、活动块上限与 TTL（对象存活时间）。所有场景都做申请/释放/重分配（分配器统一接口），带 TTL 强制释放；S31/S3 13 个实现、STM32F407 14 个实现均产出数据；`newlib libc` 仍只是参照。

| 场景 | 操作数 | 对象尺寸 B | 活动槽上限 | TTL（操作数） | 模拟对象 |
|---|---:|---:|---:|---:|---|
| scenario_proto | 300,000 | 16–128 | 192 | 4–24 | 协议小包 |
| scenario_gui | 300,000 | 32–512 | 256 | 200–4000 | GUI 对象 |
| scenario_sensor | 300,000 | 32–96 | 128 | 2–8 | 传感器采样 |
| scenario_json | 300,000 | 64–1024 | 160 | 2–16 | JSON 解析节点 |
| scenario_log | 200,000 | 128–4096 | 96 | 2000–20000 | 日志缓冲 |
| scenario_audio | 120,000 | 1024–8192 | 32 | 1000–3000 | 音频缓冲 |
| scenario_task | 150,000 | 256–2048 | 64 | 50–500 | 任务/消息 |
| scenario_stream | 250,000 | 64–4096 | 128 | 100–800 | 数据流块 |
| scenario_mixed | 400,000 | 16–2048 | 224 | 20–600 | 混合流量 |

### 4.2 汇总结果

新增 [results/scenario_summary.csv](../results/scenario_summary.csv)（每平台×实现一行）和 [results/scenario_breakdown.csv](../results/scenario_breakdown.csv)（每场景一行），由 `tools/summarize_scenarios.py` 直接从 `data/memory/*.jsonl` 的 `pool=65536` 记录生成。

**同一实现的 9 场景合计失败率在三平台一致**（见 §2.2 表）。速度方面，以 TLSF v2 为例，三个平台的场景延迟（ns/op）为：

| 场景 | ESP32-S31 | ESP32-S3 | STM32F407 | 失败 ppm（三平台相同） |
|---|---:|---:|---:|---:|
| scenario_proto | 3432.9 | 8596.0 | 11160.2 | 0 |
| scenario_gui | 1433.0 | 4033.0 | 4440.2 | 14553 |
| scenario_sensor | 3403.9 | 8594.9 | 11146.7 | 0 |
| scenario_json | 3571.9 | 8978.6 | 11647.2 | 0 |
| scenario_log | 1031.6 | 2773.1 | 3474.8 | 3745 |
| scenario_audio | 915.8 | 2459.9 | 2607.4 | 350 |
| scenario_task | 1947.7 | 7016.9 | 5583.1 | 773 |
| scenario_stream | 2238.3 | 8034.8 | 6686.6 | 40864 |
| scenario_mixed | 2342.2 | 8573.8 | 6786.4 | 10445 |

几个观察：

- TLSF v2 在 S31 上九场景加权延迟约 **2.44 µs/op**，是 S31 上失败率低于 1% 的实现中最快的；RT-Thread 官方 smem 约 2.99 µs/op，官方 TLSF 约 3.48 µs/op，FreeRTOS heap_5 约 4.79 µs/op。
- 跨芯片的延迟排序会随场景翻转：TLSF v2 在 proto/json/sensor/gui/audio/log 上 S31 < S3 < F407；在 task/stream/mixed 上 S31 < F407 < S3。不能只用一种负载给平台排总名次。
- S31 上 GUI、stream、mixed 等场景的失败率明显偏高（约 1.0%–4.1%），`scenario_*` 是故意设置活动槽/TTL 的高压场景，失败 ppm 衡量的是该负载下的有效容量；不能直接当作真实产品失败率。
- 仓库目前**没有完整工程端到端测试**（没有真实业务程序的堆栈、日志、音频播放器或网络栈跑在三平台的实测）。如果需要这种测试，应选一个相同源码的工程，记录同一指标（失败率、峰值堆、p99、耗时）并注明并发、ISR、DMA 和真实 Flash/PSRAM 路径；本报告不将其与现有 `scenario_*` 数据混用。

## 5. 复现

```powershell
# 从 data/memory/*.jsonl 重新生成应用场景汇总（stdlib only）
python .\tools\summarize_scenarios.py
```

生成文件：`results/scenario_summary.csv`（40 行：三平台 13+13+14 个实现）、`results/scenario_breakdown.csv`（360 行：40 个实现 × 9 场景）。原始数据与 SHA-256 见 [data/memory](../data/memory/) 和 [SHA256SUMS.txt](../SHA256SUMS.txt)。

## 6. 结论边界

1. 性能：S31 在三平台中场景与混合小堆吞吐最快，但“最快”随 arena 大小、实现和场景而变；官方 TLSF/multi_heap 在容量和碎片上更优。
2. 压力：`stress_fail_ppm` 是过载失败率，不是损坏率；所有 64 KB `stress` 记录 `corrupt=0`。FreeRTOS 堆在 64 KB 过载下失败率最低。
3. 稳定性：6 窗口短时测试未观察到泄漏或漂移，STM32 复测高度一致；但 S31 第二轮不完整、S3 内存未重测，不能声称全部实现都已重复通过。
4. 实战项目：当前是 9 个合成应用场景的模拟数据，不是端到端真实项目；测试是单任务、无锁、无并发/ISR，无缓存未命中与 Flash/PSRAM 等待，不能外推为产品性能或可靠性认证。
