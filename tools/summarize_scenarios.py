#!/usr/bin/env python3
"""Summarize the existing 64 KiB scenario_* records (stdlib only).

These are the nine application-scenario workloads already present in
source/MemTest/src/bench_core.c.  No hardware run is performed here; this
script only repackages the raw JSONL logs into two CSV files so the
application-scenario part of the four-test summary is reproducible.
"""
import csv
import json
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

PLATFORMS = [
    ("ESP32-S31-N16R16V", "fresh-2026-12-26",
     ["data/memory/s31_fresh_1.jsonl"]),
    ("ESP32-S3-N16R8", "reference-2026-12-22",
     ["data/memory/esp32s3_reference_20261222.jsonl"]),
    ("STM32F407VET6", "fresh-2026-12-26",
     ["data/memory/stm32_fresh_a.jsonl", "data/memory/stm32_fresh_b.jsonl"]),
]

SCENARIOS = [
    "scenario_proto", "scenario_gui", "scenario_sensor", "scenario_json",
    "scenario_log", "scenario_audio", "scenario_task", "scenario_stream",
    "scenario_mixed",
]

POOL = 65536


def load_records(files):
    by_key = {}
    for rel in files:
        for line in (ROOT / rel).read_text(encoding="utf-8").splitlines():
            line = line.strip()
            if not line.startswith("{"):
                continue
            try:
                rec = json.loads(line)
            except json.JSONDecodeError:
                continue
            case, impl = rec.get("case"), rec.get("impl")
            if (isinstance(case, str) and case.startswith("scenario_")
                    and impl and rec.get("pool") == POOL):
                by_key[(case, impl)] = rec
    return by_key


def main():
    breakdown_rows = []
    aggregate_rows = []

    for platform, dataset, files in PLATFORMS:
        by_key = load_records(files)
        impls = sorted({impl for _, impl in by_key})
        missing = [(impl, sc) for impl in impls for sc in SCENARIOS
                   if (sc, impl) not in by_key]
        if missing:
            raise SystemExit("missing scenario records: %r" % (missing[:5],))

        for impl in impls:
            for sc in SCENARIOS:
                r = by_key[(sc, impl)]
                breakdown_rows.append({
                    "platform": platform,
                    "dataset": dataset,
                    "impl": impl,
                    "scenario": sc,
                    "pool_bytes": POOL,
                    "ops": r["ops"],
                    "total_ns": r["total_ns"],
                    "ns_per_op_x100": r["ns_per_op_x100"],
                    "fail_count": r["n_fail"],
                    "fail_rate_ppm": r["fail_rate_ppm"],
                    "peak_bytes": r["peak_bytes"],
                    "peak_live": r["peak_live"],
                    "peak_block": r["peak_block"],
                })

            recs = [by_key[(sc, impl)] for sc in SCENARIOS]
            ops = sum(r["ops"] for r in recs)
            total_ns = sum(r["total_ns"] for r in recs)
            n_fail = sum(r["n_fail"] for r in recs)
            aggregate_rows.append({
                "platform": platform,
                "dataset": dataset,
                "impl": impl,
                "pool_bytes": POOL,
                "scenarios": len(recs),
                "ops": ops,
                "total_ns": total_ns,
                "weighted_ns_per_op_x100": (total_ns * 100 + ops // 2) // ops,
                "fail_count": n_fail,
                "fail_rate_ppm": (n_fail * 1_000_000 + ops // 2) // ops,
            })
        print("OK", platform, "impls=", len(impls), "scenario rows=",
              len(impls) * len(SCENARIOS))

    out_dir = ROOT / "results"
    out_dir.mkdir(exist_ok=True)
    for name, rows in [
        ("scenario_breakdown.csv", breakdown_rows),
        ("scenario_summary.csv", aggregate_rows),
    ]:
        with (out_dir / name).open("w", encoding="utf-8", newline="") as f:
            writer = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
            writer.writeheader()
            writer.writerows(rows)
        print("wrote", out_dir / name, "rows=", len(rows))


if __name__ == "__main__":
    main()
