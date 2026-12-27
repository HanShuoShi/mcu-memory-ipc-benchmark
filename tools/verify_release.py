#!/usr/bin/env python3
"""Offline integrity checks for the public release snapshot (stdlib only)."""
import csv
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def sha(path):
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    checked = 0
    for line in (ROOT / "SHA256SUMS.txt").read_text(encoding="ascii").splitlines():
        expected, rel = line.split("  ", 1)
        path = ROOT / rel
        if not path.is_file():
            raise SystemExit("missing " + rel)
        actual = sha(path)
        if actual != expected:
            raise SystemExit("SHA-256 mismatch " + rel)
        checked += 1
    print("SHA256 OK files=", checked)

    for name in ("esp32s31_ipc.jsonl", "esp32s3_ipc.jsonl", "stm32f407_ipc.jsonl"):
        recs = [json.loads(x) for x in (ROOT / "data/ipc" / name).read_text(encoding="utf-8").splitlines() if x.strip()]
        assert len(recs) == 47 and sum(r.get("case") == "ipc" for r in recs) == 45
        assert sum(bool(r.get("meta")) for r in recs) == 1
        assert sum(r.get("case") == "done" for r in recs) == 1
        print("IPC capture OK", name, "records=47 trials=45")

    s31 = [json.loads(x) for x in (ROOT / "data/memory/s31_fresh_1.jsonl").read_text(encoding="utf-8").splitlines() if x.strip()]
    assert len(s31) == 512 and sum(bool(r.get("meta")) for r in s31) == 1
    assert sum(r.get("case") == "begin" for r in s31) == 17
    assert sum(r.get("case") == "done" for r in s31) == 1
    assert len(s31) - 1 - 17 - 1 == 17 * 29
    print("S31 memory primary OK records=512 jobs=17 results=493")

    partial = [json.loads(x) for x in (ROOT / "data/memory/s31_fresh_2_partial.jsonl").read_text(encoding="utf-8").splitlines() if x.strip()]
    assert len(partial) == 263 and not any(r.get("case") == "done" for r in partial)
    print("S31 memory repeat attempt labeled partial OK records=263 done=0")

    for plat in ("stm32f407_ipc.jsonl", "esp32s3_ipc.jsonl", "esp32s31_ipc.jsonl"):
        recs = [json.loads(x) for x in (ROOT / "data/ipc" / plat).read_text(encoding="utf-8").splitlines() if x.strip()]
        for r in recs:
            if r.get("case") == "ipc":
                assert r["instructions"] == r["iters"] * r["instr_per_iter"]
                assert r["ipc_x1000"] == r["instructions"] * 1000 // r["cycles"]
    print("IPC integer checks OK")

    expected_rows = {
        "performance_detail.csv": 40,
        "stress_detail.csv": 40,
        "stability_summary.csv": 40,
        "stability_windows.csv": 240,
        "scenario_detail.csv": 360,
        "scenario_weighted.csv": 40,
    }
    tables = {}
    for name, expected in expected_rows.items():
        with (ROOT / "results" / name).open(encoding="utf-8-sig", newline="") as f:
            tables[name] = list(csv.DictReader(f))
        assert len(tables[name]) == expected, (name, len(tables[name]))
        print("supplement table OK", name, "rows=", expected)
    assert all(int(r["corrupt"]) == 0 for r in tables["stress_detail.csv"])
    assert all(int(r["ops"]) == 30000 for r in tables["stability_windows.csv"])
    assert all(int(r["ops_total"]) == 2320000 for r in tables["scenario_weighted.csv"])
    assert all(int(r["ops"]) > 0 for r in tables["scenario_detail.csv"])
    print("supplement invariants OK: stress corrupt=0, six 30k windows, nine-scenario total=2,320,000 ops")
    print("ALL PUBLIC INTEGRITY CHECKS PASSED")


if __name__ == "__main__":
    main()
