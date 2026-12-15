"""Зведення результатів ApacheBench: медіана за повторами для кожного сервера."""

import re
import statistics
import sys
from pathlib import Path

out = Path(sys.argv[1])
runs = int(sys.argv[2])


def parse(path):
    t = path.read_text()
    g = lambda pat: float(re.search(pat, t, re.M).group(1))
    pct = dict(re.findall(r"^\s+(\d+)%\s+(\d+)", t, re.M))
    return {
        "rps": g(r"Requests per second:\s+([\d.]+)"),
        "mean_ms": g(r"Time per request:\s+([\d.]+) \[ms\] \(mean\)$"),
        "p50_ms": float(pct["50"]),
        "p95_ms": float(pct["95"]),
        "p99_ms": float(pct["99"]),
        "failed": g(r"Failed requests:\s+(\d+)"),
        "non2xx": g(r"Non-2xx responses:\s+(\d+)") if "Non-2xx" in t else 0.0,
    }


rows = {}
for name in ("cpp", "py"):
    res = [parse(out / f"{name}_ab_{i}.txt") for i in range(1, runs + 1)]
    rss = [int((out / f"{name}_rss_{i}.txt").read_text().strip() or 0) for i in range(1, runs + 1)]
    row = {k: statistics.median(r[k] for r in res) for k in res[0]}
    row["rss_mb"] = max(rss) / 1024
    row["rps_all"] = [r["rps"] for r in res]
    rows[name] = row

lines = ["metric,cpp,python"]
for k in ("rps", "mean_ms", "p50_ms", "p95_ms", "p99_ms", "failed", "non2xx", "rss_mb"):
    lines.append(f"{k},{rows['cpp'][k]:.2f},{rows['py'][k]:.2f}")
lines.append(f"rps_ratio_cpp_to_py,{rows['cpp']['rps'] / rows['py']['rps']:.2f},")
(out / "summary.csv").write_text("\n".join(lines) + "\n")
print("\n".join(lines))
print("RPS за повторами: C++", rows["cpp"]["rps_all"], "Python", rows["py"]["rps_all"])
