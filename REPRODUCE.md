# 复现与核验说明

这是一个**测试时的源码/数据快照**，不是安装脚本。原始构建脚本含作者本机 ESP-IDF/工具链绝对路径，公开副本已将 Windows 用户名替换为 `<user>`。需要按你的安装位置调整路径。

## 1. 先校验公开文件

用仓库根目录为基准计算 SHA-256，与 [SHA256SUMS.txt](SHA256SUMS.txt) 对照。例如 PowerShell：

```powershell
Get-FileHash .\data\ipc\esp32s31_ipc.jsonl -Algorithm SHA256
```

`SHA256SUMS.txt` 使用 `hash␠␠relative/path`，UTF-8/ASCII、LF 行尾。若从 GitHub Release zip 解压，顶层目录不影响各相对路径。

## 2. 不重新烧录，只重算表格

需要 Python 3.10+、Pillow（仅内存图表）。

IPC 汇总直接读 `data/ipc/`：

```powershell
python .\source\ipc_run_20261226\tools\analyze_ipc.py
```

若解压后移动了目录，请保持 `source/ipc_run_20261226/tools` 的上一级结构；脚本用相对其自身的位置寻找 `data/ipc`。它检查每平台 1 meta + 45 trial + 1 done、每内核 9 trials、指令数整数口径。

内存归一化脚本 `source/hardware_run_20261226/tools/analyze_run.py` 期望相邻的 `source/MemTest/{tools,report}` 与 `source/hardware_run_20261226/data` 布局；原始 S3 历史数据重命名放在 `data/memory/`。复算前可将对应 JSONL 复制到脚本预期的 `data/` 并保持值/行不变。它的“新测 STM32 A/B”和“S31 主样本”路径和内容见测试目录。公开的主结果表在 `results/`，每行可直接回链原始 trial 的 cycles。

2026-12-27 的性能细表/压力/稳定性/场景模拟表可以直接从公开数据重算，无额外依赖：

```powershell
python .\tools\analyze_supplement.py
```

它只读 `results/memory_metrics_all.json`、`data/memory/` 原始JSONL和 `source/MemTest/report/analysis.json` 的历史S3指标，输出 `results/performance_detail.csv`、`stress_detail.csv`、`stability_summary.csv`、`stability_windows.csv`、`scenario_detail.csv`、`scenario_weighted.csv`。这些是同一批实机数据的派生表，不是新的硬件运行；场景模拟不是完整实际应用。

仓库还合入了另一套独立的场景汇总脚本（与上述表来自同一原始数据）：

```powershell
python .\tools\summarize_scenarios.py
```

它只读取 `data/memory/*.jsonl` 中的 `scenario_*`、`pool==65536` 记录，生成 `results/scenario_summary.csv`（平台×实现，40行）与 `results/scenario_breakdown.csv`（平台×实现×场景，360行），不修改原始数据。合计字段为 ops/n_fail/total_ns 求和；`weighted_ns_per_op_x100=(total_ns*100)/ops`、`fail_rate_ppm=(n_fail*1000000)/ops` 四舍五入。测试定义、四类测试表与边界见 [docs/four_test_categories.md](docs/four_test_categories.md)。该文档的“实战项目场景”仍是既有九类合成负载，不是完整工程端到端实测。

## 3. 内存实验环境

- **S3**：内存历史数据由 ESP-IDF v5.5.6、xtensa-esp-elf-gcc 14.2.0 构建，原内存固件 meta 记的 cycles_per_ns 为 160 MHz；本轮新 IPC 固件单独配置到 240 MHz，二者不要混为同一个实验频率。
- **S31**：官方 ESP-IDF v6.1.1，riscv32-esp-elf-gcc 15.2.0；实际运行配置 320 MHz。原机 v5.5.6 不支持 ESP32-S31，需要在用户目录独立安装 v6.1.1。S31 构建副本 `source/hardware_run_20261226/firmware/s31/build_s31.ps1` 中有：
  - GCC 15 对旧参考代码的警告降级为警告（`-Wno-error`，未改算法）；
  - 安装版 GCC 的 `-fno-rtti` multilib 头文件长路径兼容 `-isystem`；
  - 打包官方 TLSF 的内部辅助符号在 S31 镜像里改名，避免和 IDF v6.1.1 堆组件冲突，不影响分配行为。
- **STM32**：arm-none-eabi-gcc 14.2/14.2.1，裸机 C/汇编，OpenOCD + ST-LINK 烧录/读 CCM；启动时 PA9/PA10 配为 USART1，结果同时存 CCM `0x10000000`。
- 所用源码/适配器/随机种子/25% 缩放均在 `source/MemTest`、`source/hardware_run_20261226`。
- S31 烧录的是 `firmware/prebuilt/memory_s31_merged.bin`（SHA-256 见清单）；烧录前整片备份**不在公开仓库**。

## 4. IPC 固件构建与采数

五组内核在 `source/ipc_run_20261226/firmware/common/ipc_kernels.c`；三平台共用同序号逻辑操作：

| kernel | 主体/轮 | 加控制/轮 |
|---|---:|---:|
| alu_dep | 16 条依赖加 | 18 |
| alu_indep | 3 累加器、16 条加 | 18 |
| mul_dep | 16 条依赖低 32 位乘 | 18 |
| mul_indep | 4 累加器、16 条乘 | 18 |
| load_dep | 8 条依赖字加载 | 10 |

构建脚本（将 `<user>` 改为实际用户、确认对应工具链已安装）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\source\ipc_run_20261226\firmware\stm32\build_ipc_stm32.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File .\source\ipc_run_20261226\firmware\esp32\build_ipc.ps1 -Target s3
powershell -NoProfile -ExecutionPolicy Bypass -File .\source\ipc_run_20261226\firmware\esp32\build_ipc.ps1 -Target s31
```

S31 脚本依赖 `C:\Users\<user>\esp\v6.1.1\esp-idf-v6.1.1` 与同级 `tools-v611`，并带有与内存构建相同的 GCC multilib 头路径参数；S3 依赖 `C:\espb\idf_env.ps1` 指向的 IDF v5.5.6（可按你的 ESP-IDF 环境重设）。脚本只生成/复制构建物到 `source/.../artifacts` 对应树，不抓取外部资源。

测试时的实际镜像在 `firmware/prebuilt/`：

- `ipc_s31_merged.bin`：`0x0` 合并烧录，COM3，ESP32-S31；
- `ipc_s3_merged.bin`：`0x0` 合并烧录，COM4，ESP32-S3；
- `ipc_stm32.bin`：STM32F407 Flash 起始 `0x08000000`，用 ST-LINK SWD。

采数：

```powershell
python .\source\ipc_run_20261226\tools\capture_fresh.py COM3 <out.jsonl> <raw.txt> --timeout 60
# STM32 烧录/复位后用 capture_stm32_ipc.ps1 等 CCM magic 并转 JSONL
```

固件收到复位后运行一次并从 UART/CCM 输出原始 trials，结束打印 `{"case":"done"}`；不需要联网。周期来自 DWT CYCCNT / Xtensa CCOUNT / RISC-V mcycle。指令计数需对 ELF 反汇编核对，不能只相信源码注释；审计见 `results/instruction_audit.json`。

## 5. 已知不可声称的事

- 没有完整 16 MiB PSRAM 扫池；只测 1 MiB 四实现。
- S31 第二轮只到 8 个实现，移植版 RT-Thread 处停滞；正式结果以第一轮完整样本为准并保留该异常。
- S3 内存为早期实测同工作区数据，不是 2026-12-26 新重烧。
- IPC 只有 CPU0/单核；不是第二主核、SMP、LP 核或生产业务的 IPC。
- 没有任何并发/长时老化/产品认证结论。用 Issue 报告时请带原始数据与可复验步骤。
