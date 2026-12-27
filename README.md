# MCU Memory Allocator & IPC Benchmark (ESP32-S31 / ESP32-S3 / STM32F407VET6)

公开实测数据、中文技术文章、可复现固件源码和预先构建的测试镜像。  
Published: 2026-12-26 · Supplemented: 2026-12-27 · 作者：[@HanShuoShi](https://github.com/HanShuoShi)

## 阅读

**主文章（中文）：[ARTICLE.zh-CN.md](ARTICLE.zh-CN.md)**

**2026-12-27 补充四类测试细表：[SUPPLEMENT.zh-CN.md](SUPPLEMENT.zh-CN.md)** ——压力/数据完整性、六窗口稳定性、九类实战场景模拟、固定尺寸与存活规模性能曲线。补充是从同一批原始 trial 重新分析并修订文档口径，没有把旧数据标成新测；仍旧是单核、合成负载，不是完整实际应用项目认证。

同日还合入了另一份按四类测试组织的汇总：[docs/four_test_categories.md](docs/four_test_categories.md)。它对应 [scenario_summary.csv](results/scenario_summary.csv)、[scenario_breakdown.csv](results/scenario_breakdown.csv) 和 [tools/summarize_scenarios.py](tools/summarize_scenarios.py)；`SUPPLEMENT.zh-CN.md` 则对应更细的 `performance_detail/stress_detail/stability_*/scenario_detail/scenario_weighted` 六张表及 `tools/analyze_supplement.py`。两套派生表均来自同一批原始 JSONL，口径一致，均未新增上板测量。

文章同时讨论两套实验：

1. **内存分配器横向对比**：ESP32-S31 片内 64 KB 上新测 13 个通用/可移植实现，以及 STM32F407、ESP32-S3 的实机对照。包含 FreeRTOS 官方 heap_4/heap_5、RT-Thread 官方 small-memory 与工程内移植版、作者自研的 TLSF v2、bitmap、多级链表等。
2. **标量 IPC 微基准**：三颗芯片新测五组手写汇编循环（依赖/独立整数加、依赖/独立整数乘、依赖加载），用各自硬件周期计数器和反汇编计数得到 IPC。

## 一眼看结论

- ESP32-S31 64 KB 片内 RAM：**TLSF v2 综合最均衡**，混合 1.79 µs/op、p99 2.72 µs；官方 TLSF/multi_heap 的容量与碎片更高，并非 v2 每项都第一。
- RTOS 内存管理没有全平台赢家：ESP32-S31/S3 上 RT-Thread 官方 smem 更快，STM32F407 上 FreeRTOS heap_5 更快且容量更大。
- IPC（INT ALU / 独立整数乘 / 依赖加载）：S31 **1.000 / 1.000 / 0.588**，S3 **0.857 / 0.900 / 0.500**，STM32F407 **0.818 / 0.474 / 0.500**。这是热 SRAM 标量微基准，不是业务 IPC。

## 重要口径

- **内存 S31、STM32 是本轮新测；内存 S3 使用同一工程 2026-12-22 的真实历史数据**，本轮 S3 COM4 错误 31 未成功重测。IPC 三平台全部是本轮新测。
- S31 内存主样本完整；独立第二轮在 8 个实现后、进入工程内 RT-Thread 移植版时停止输出，未完成。未把该轮混入主结果，原始前缀公开。
- S31 的 16 MB PSRAM 只验证初始化和 **1 MiB** 代表性子池；没有做 16 MiB 全量压测。
- 内存测试是单任务、无锁竞争；IPC 是三平台 **CPU0/单核**、热 IRAM/SRAM、静态汇编计数，不涵盖 LP 核、第二主核并发、FPU/DSP、缓存未命中或 PSRAM。
- 被测 TLSF v2、bitmap、多级链路由仓库作者编写，属于利益相关披露，见 [NOTICE.md](NOTICE.md)。

## 目录

| 路径 | 内容 |
|---|---|
| [ARTICLE.zh-CN.md](ARTICLE.zh-CN.md) | 可直接阅读/引用的完整中文技术文章 |
| [SUPPLEMENT.zh-CN.md](SUPPLEMENT.zh-CN.md) | 2026-12-27新增：性能细表、压力、稳定性、九类场景模拟完整分析 |
| [docs/](docs/) | 两套实验的详细原始报告、独立的四类测试汇总与场景表说明（针对发布包调整了链接与个人路径） |
| [results/](results/) | 归一化 CSV、JSON 指标、反汇编计数审计、补充四类测试细表 |
| [data/memory/](data/memory/) | 内存原始 JSONL：S31 主样本/未完成复测前缀、STM32 A/B、S3 历史数据 |
| [data/ipc/](data/ipc/) | 三颗芯片各 47 行 IPC 原始记录 |
| [figures/](figures/) | S31 混负载与 p99 图 |
| [source/](source/) | 测试时的公共引擎、分配器源码、S31 移植、IPC 汇编/裸机/ESP 工程及脚本 |
| [firmware/prebuilt/](firmware/prebuilt/) | 实际测试的 S31 内存固件、三平台 IPC 固件 bin（不含备份 dump） |
| [REPRODUCE.md](REPRODUCE.md) | 环境、命令、校验及已知限制 |
| [SHA256SUMS.txt](SHA256SUMS.txt) | 仓库主要公开文件的 SHA-256 |
| [NOTICE.md](NOTICE.md) | 第三方代码/许可证、作者利益披露与无担保声明 |

## 数据校验

原始记录不是手填表格：

```text
S31 memory:       512 JSON records = 1 meta + 17 begin + 17×29 results + 1 done
STM32 memory:     A/B fresh files each seal with magic 0x4D454D42
IPC all three:    47 JSON records each = 1 meta + 5 kernels×9 trials + 1 done
```

发布时的校验文件是 [SHA256SUMS.txt](SHA256SUMS.txt)。发行包下载、问题复现和引用建议见 [REPRODUCE.md](REPRODUCE.md)。

## 引用

如用于文章、报告或教学，请引用本文仓库并注明测试日期与范围；不要省略“单核、热 SRAM、合成微基准”等限制。

```text
HanShuoShi. MCU Allocator & Scalar IPC Benchmarks on ESP32-S31, ESP32-S3 and STM32F407VET6.
Public benchmark repository, 2026-12-26.
https://github.com/HanShuoShi/mcu-memory-ipc-benchmark
```

第三方组件归属及许可证保留在对应源文件/目录中；仓库整体不是任何自研分配器的生产安全认证。
