# -*- coding: utf-8 -*-
"""Derive the 2026-12-27 supplementary performance/stress/stability/scenario tables.

Inputs are already-published raw measurements only; no new hardware readings
are synthesized or estimated here. Run from any directory.
"""
from __future__ import annotations

import csv
import json
import statistics
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "results"
OUT.mkdir(exist_ok=True)

PLATFORMS = {
    "ESP32-S31-N16R16V": {
        "dataset": "fresh-2026-12-26",
        "raw": [ROOT / "data/memory/s31_fresh_1.jsonl"],
    },
    "ESP32-S3-N16R8": {
        "dataset": "reference-2026-12-22",
        "raw": [ROOT / "data/memory/esp32s3_reference_20261222.jsonl"],
    },
    "STM32F407VET6": {
        "dataset": "fresh-2026-12-26",
        "raw": [ROOT / "data/memory/stm32_fresh_a.jsonl", ROOT / "data/memory/stm32_fresh_b.jsonl"],
    },
}

SCENARIO_ORDER = [
    "scenario_proto", "scenario_gui", "scenario_sensor", "scenario_json",
    "scenario_log", "scenario_audio", "scenario_task", "scenario_stream", "scenario_mixed",
]
FIXED = [16, 32, 64, 128, 256, 1024]
SCALE = [8, 16, 32, 64, 128, 256]


def load_jsonl(path):
    rows = []
    for line in path.read_text(encoding="utf-8-sig", errors="replace").splitlines():
        line = line.strip().lstrip("\ufeff")
        if not line.startswith("{"):
            continue                    # boot/ROM log lines in the historical UART capture
        try:
            rows.append(json.loads(line))
        except json.JSONDecodeError:
            continue
    return rows


def write_csv(name, rows):
    path = OUT / name
    with path.open("w", newline="", encoding="utf-8-sig") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0]))
        w.writeheader()
        w.writerows(rows)
    print(name, len(rows), "rows")


def pos_or_blank(x):
    return round(x, 3) if isinstance(x, (int, float)) and x > 0 else ""


def main():
    m = json.loads((ROOT / "results/memory_metrics_all.json").read_text(encoding="utf-8"))
    prior = json.loads((ROOT / "source/MemTest/report/analysis.json").read_text(encoding="utf-8"))
    metrics = {
        "ESP32-S31-N16R16V": m["fresh_s31"],
        "ESP32-S3-N16R8": prior["esp"],
        "STM32F407VET6": m["fresh_stm32"],
    }

    perf, stress, stab_summary, stab_windows, scenarios = [], [], [], [], []
    weighted = []
    for plat, info in PLATFORMS.items():
        raw = []
        for path in info["raw"]:
            raw += load_jsonl(path)
        raw = [r for r in raw if r.get("impl")]
        by = {(r["case"], r["impl"]): r for r in raw if r.get("pool", 65536) == 65536}
        impls = list(dict.fromkeys(r["impl"] for r in raw if r.get("case") == "begin" and r.get("pool", 65536) == 65536))
        for impl in impls:
            mv = metrics[plat].get(f"{impl}|65536|0")
            if mv is None:
                continue
            row = {
                "platform": plat, "dataset": info["dataset"], "impl": impl,
                "pool_bytes": 65536, "cpu_scope": "single_task_one_core",
                "mixed_ns_per_op": round(mv["thr_mixed_ns"], 3),
            }
            for size in FIXED:
                key = str(size)
                row[f"fixed{size}_ns_per_pair"] = pos_or_blank(mv.get("fixed", {}).get(key, mv.get("fixed", {}).get(size, 0)))
            for size in SCALE:
                row[f"scale{size}_ns_per_op"] = pos_or_blank(mv.get("scale", {}).get(str(size), mv.get("scale", {}).get(size, 0)))
            for q in ("p50_cyc", "p90_cyc", "p99_cyc", "p999_cyc", "max_cyc"):
                row[f"latency_{q.removesuffix('_cyc')}_ns"] = round(mv["lat"][q], 3)
            perf.append(row)

            sr = by[("stress", impl)]
            ops = sr["ops"]
            stress.append({
                "platform": plat, "dataset": info["dataset"], "impl": impl,
                "pool_bytes": 65536, "ops": ops,
                "n_alloc": sr["n_alloc"], "n_free": sr["n_free"],
                "n_realloc": sr["n_realloc"], "n_fail": sr["n_fail"],
                "n_realloc_fail": sr["n_realloc_fail"],
                "fail_rate_ppm": sr["fail_rate_ppm"], "corrupt": sr["corrupt"],
                "data_integrity_pass": sr["pass"],
                "peak_live_bytes": sr["peak_bytes"], "peak_live_blocks": sr["peak_live"],
                "total_ns": sr["total_ns"], "ns_per_op": round(sr["total_ns"] / ops, 3),
            })

            st = mv["stab"]
            ws = st["w"]
            srow = {
                "platform": plat, "dataset": info["dataset"], "impl": impl,
                "window_count": 6, "ops_per_window": by[("stability", impl)]["ops_per_window"],
                "drift_last_over_first_x": st["drift"],
                "drift_last_over_first_pct": round((ws[-1] / ws[0] - 1) * 100, 3) if ws[0] else "",
                "cv_across_windows_pct": round(statistics.pstdev(ws) / statistics.mean(ws) * 100, 3),
                "end_leak_bytes_reported": st["leak"],
            }
            for i, ns in enumerate(ws):
                srow[f"w{i}_ns"] = ns
                stab_windows.append({
                    "platform": plat, "impl": impl, "window": i, "ops": by[("stability", impl)]["ops_per_window"],
                    "total_ns": ns, "ns_per_op": round(ns / by[("stability", impl)]["ops_per_window"], 3),
                    "reported_available_bytes": st["w_avail"][i],
                })
            stab_summary.append(srow)

            total_ops = total_fail = 0
            for name in SCENARIO_ORDER:
                r = by[(name, impl)]
                total_ops += r["ops"]
                total_fail += r["n_fail"]
                scenarios.append({
                    "platform": plat, "dataset": info["dataset"], "impl": impl, "scenario": name,
                    "ops": r["ops"], "total_ns": r["total_ns"],
                    "ns_per_op": round(r["total_ns"] / r["ops"], 3),
                    "n_alloc": r["n_alloc"], "n_free": r["n_free"], "n_fail": r["n_fail"],
                    "fail_rate_ppm": r["fail_rate_ppm"],
                    "success_pct": round((1 - r["n_fail"] / r["ops"]) * 100, 4),
                    "peak_live_bytes": r["peak_bytes"], "peak_live_blocks": r["peak_live"],
                    "peak_block_bytes": r["peak_block"],
                })
            weighted.append({
                "platform": plat, "dataset": info["dataset"], "impl": impl,
                "scenarios": len(SCENARIO_ORDER), "ops_total": total_ops, "n_fail_total": total_fail,
                "weighted_fail_ppm": round(total_fail / total_ops * 1_000_000, 2),
                "weighted_success_pct": round((1 - total_fail / total_ops) * 100, 4),
            })
    write_csv("performance_detail.csv", perf)
    write_csv("stress_detail.csv", stress)
    write_csv("stability_windows.csv", stab_windows)
    write_csv("stability_summary.csv", stab_summary)
    write_csv("scenario_detail.csv", scenarios)
    write_csv("scenario_weighted.csv", weighted)

    # Print compact views used to write narrative; no derived value is invented.
    for plat in PLATFORMS:
        print("\n==", plat, "==")
        for r in sorted((x for x in stress if x["platform"] == plat), key=lambda x: x["ns_per_op"]):
            print("stress", r["impl"], r["ns_per_op"], r["fail_rate_ppm"], r["corrupt"])
        for r in sorted((x for x in weighted if x["platform"] == plat), key=lambda x: x["weighted_fail_ppm"]):
            print("scenario", r["impl"], r["weighted_fail_ppm"], r["weighted_success_pct"])
        print("stability drift range", min(x["drift_last_over_first_x"] for x in stab_summary if x["platform"] == plat),
              max(x["drift_last_over_first_x"] for x in stab_summary if x["platform"] == plat),
              "max CV", max(x["cv_across_windows_pct"] for x in stab_summary if x["platform"] == plat),
              "leaks", sorted(set(x["end_leak_bytes_reported"] for x in stab_summary if x["platform"] == plat)))


if __name__ == "__main__":
    main()
