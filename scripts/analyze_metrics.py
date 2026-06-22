#!/usr/bin/env python3
"""
MemCache metrics analyzer — generates Excel-compatible CSV tables
Usage:
  python analyze_metrics.py stats.csv                        # print summary + generate CSVs
  python analyze_metrics.py stats.csv --window 5              # custom window size in seconds (default 10)
  python analyze_metrics.py stats.csv --out my_report         # custom output filename prefix
"""

import sys
import os
import csv
from datetime import datetime


def load_csv(path):
    if not os.path.exists(path):
        print(f"ERROR: file not found: {path}")
        sys.exit(1)

    if os.path.getsize(path) == 0:
        print(f"ERROR: file is empty: {path}")
        sys.exit(1)

    rows = []
    with open(path, newline='') as f:
        reader = csv.DictReader(f)
        if reader.fieldnames is None:
            print(f"ERROR: cannot parse CSV header: {path}")
            sys.exit(1)

        if 'timestamp' not in reader.fieldnames:
            print(f"ERROR: CSV missing 'timestamp' column. Is this from collect_metrics.sh?")
            print(f"  actual columns: {reader.fieldnames}")
            sys.exit(1)

        for line_no, r in enumerate(reader, start=2):
            if not any(v.strip() if isinstance(v, str) else True for v in r.values()):
                continue
            try:
                for k in r:
                    if k != 'timestamp':
                        try:
                            r[k] = float(r[k]) if '.' in r[k] else int(r[k])
                        except (ValueError, TypeError):
                            r[k] = 0
                rows.append(r)
            except Exception as e:
                print(f"WARNING: skipping row {line_no}, parse error: {e}")
                continue

    if not rows:
        print("ERROR: CSV has header but no valid data rows")
        sys.exit(1)

    return rows


def print_summary(rows):
    first = rows[0]
    last = rows[-1]

    def delta(col):
        return (last.get(col, 0) or 0) - (first.get(col, 0) or 0)

    ts_first = int(first['timestamp'])
    ts_last = int(last['timestamp'])
    duration_s = (ts_last - ts_first) / 1000

    if duration_s <= 0:
        print("WARNING: time span is 0, possibly only one sample")
        duration_s = 1

    print(f"=== MemCache Summary ===")
    print(f"Time span: {duration_s:.0f}s ({duration_s/60:.1f}min)")
    print(f"Samples: {len(rows)} (avg interval {duration_s/len(rows):.1f}s)")
    print()

    print(f"--- Current Capacity ---")
    for m in ['hbm', 'dram', 'ssd']:
        total = last.get(f'{m}_total', 0) or 0
        used  = last.get(f'{m}_used', 0) or 0
        pct   = last.get(f'{m}_pct', 0) or 0
        print(f"  {m.upper():6s}: {used:>12,d} / {total:>12,d} bytes ({pct}%)")
        if total == 0:
            print(f"          ^^^ {m.upper()} capacity is 0, medium may not be enabled")

    print(f"\n--- Request Totals ---")
    ops = [
        ("Put       ", "put_req", "put_ok", "put_fail"),
        ("PutBatch  ", "put_batch_req", "put_batch_ok", "put_batch_fail"),
        ("Get       ", "get_req", "get_ok", "get_fail"),
        ("GetBatch  ", "get_batch_req", "get_batch_ok", "get_batch_fail"),
    ]
    all_zero = True
    for name, req_col, ok_col, fail_col in ops:
        req = delta(req_col)
        ok  = delta(ok_col)
        fail = delta(fail_col)
        qps = req / duration_s if duration_s > 0 else 0
        rate = ok / req * 100 if req > 0 else 0
        print(f"  {name}: req={req:>8,d}  ok={ok:>8,d}  fail={fail:>6,d}  QPS={qps:.1f}  success_rate={rate:.1f}%")
        if req > 0:
            all_zero = False

    if all_zero:
        print("  WARNING: all request counters are 0, make sure a workload is running")

    print(f"\n--- Eviction ---")
    evict_total  = delta("evict_total")
    evict_to_ssd = delta("evict_to_ssd")
    ssd_del      = delta("ssd_evict_del")
    mem_del      = delta("mem_evict_del")
    print(f"  Total evictions:    {evict_total:>8,d}")
    print(f"  ├─ Write to SSD:    {evict_to_ssd:>8,d}  ({(evict_to_ssd/evict_total*100 if evict_total else 0):.1f}%)")
    print(f"  ├─ SSD in-place del: {ssd_del:>8,d}")
    print(f"  └─ Mem in-place del: {mem_del:>8,d}")

    print(f"\n--- Rewarm ---")
    rewarm_total = delta("rewarm_total")
    rewarm_fail  = delta("rewarm_fail")
    rewarm_rate  = rewarm_total / duration_s if duration_s > 0 else 0
    fail_rate    = rewarm_fail / rewarm_total * 100 if rewarm_total > 0 else 0
    print(f"  Total rewarms: {rewarm_total:>8,d}  (QPS: {rewarm_rate:.1f})")
    print(f"  Failures:      {rewarm_fail:>8,d}  (failure rate: {fail_rate:.1f}%)")

    print(f"\n--- Capacity Delta ---")
    for m in ['hbm', 'dram', 'ssd']:
        used_delta = delta(f'{m}_used')
        total_delta = delta(f'{m}_total')
        pct_first = first.get(f'{m}_pct', 0) or 0
        pct_last  = last.get(f'{m}_pct', 0) or 0
        print(f"  {m.upper():6s}: used {used_delta:>+15,d} bytes  ({pct_first}% -> {pct_last}%)")


def generate_window_csv(rows, window_s, out_prefix):
    """Generate per-window delta CSV for bar charts in Excel"""
    ts_ms = [int(r['timestamp']) for r in rows]
    t0 = ts_ms[0]
    window_ms = window_s * 1000

    buckets = []
    window_starts = []
    next_start = t0

    for i, t in enumerate(ts_ms):
        if t >= next_start:
            buckets.append(rows[i])
            window_starts.append(next_start)
            next_start += window_ms
            while t >= next_start:
                buckets.append(rows[i])
                window_starts.append(next_start)
                next_start += window_ms

    if not buckets:
        print("WARNING: not enough data for window table")
        return

    def win_delta(col, j):
        if j == 0:
            return (buckets[0].get(col, 0) or 0) - (rows[0].get(col, 0) or 0)
        return (buckets[j].get(col, 0) or 0) - (buckets[j-1].get(col, 0) or 0)

    path = f"{out_prefix}_window_{window_s}s.csv"
    with open(path, 'w', newline='') as f:
        writer = csv.writer(f)
        writer.writerow([
            "window_start",
            "put_req", "put_ok", "put_fail",
            "get_req", "get_ok", "get_fail",
            "evict_to_ssd", "ssd_evict_del", "mem_evict_del",
            "rewarm_total", "rewarm_fail",
            "dram_used_delta", "hbm_used_delta", "ssd_used_delta"
        ])
        for j in range(len(buckets)):
            ts_label = datetime.fromtimestamp(window_starts[j] / 1000).strftime('%Y-%m-%d %H:%M:%S')
            writer.writerow([
                ts_label,
                max(0, win_delta('put_req', j) + win_delta('put_batch_req', j)),
                max(0, win_delta('put_ok', j) + win_delta('put_batch_ok', j)),
                max(0, win_delta('put_fail', j) + win_delta('put_batch_fail', j)),
                max(0, win_delta('get_req', j) + win_delta('get_batch_req', j)),
                max(0, win_delta('get_ok', j) + win_delta('get_batch_ok', j)),
                max(0, win_delta('get_fail', j) + win_delta('get_batch_fail', j)),
                max(0, win_delta('evict_to_ssd', j)),
                max(0, win_delta('ssd_evict_del', j)),
                max(0, win_delta('mem_evict_del', j)),
                max(0, win_delta('rewarm_total', j)),
                max(0, win_delta('rewarm_fail', j)),
                win_delta('dram_used', j),
                win_delta('hbm_used', j),
                win_delta('ssd_used', j),
            ])

    print(f"Window delta table: {path}  ({len(buckets)} windows, {window_s}s each)")
    print(f"  -> Open in Excel, select data -> Insert -> Bar/Column chart")


def generate_cumulative_csv(rows, out_prefix):
    """Generate cumulative CSV for line charts in Excel"""
    path = f"{out_prefix}_cumulative.csv"
    with open(path, 'w', newline='') as f:
        writer = csv.writer(f)
        writer.writerow([
            "timestamp",
            "hbm_pct", "dram_pct", "ssd_pct",
            "hbm_used", "hbm_total",
            "dram_used", "dram_total",
            "ssd_used", "ssd_total",
            "put_req_total", "put_ok_total", "put_fail_total",
            "get_req_total", "get_ok_total", "get_fail_total",
            "evict_to_ssd_total", "ssd_evict_del_total", "mem_evict_del_total",
            "rewarm_total", "rewarm_failed_total",
            "key_count"
        ])
        for r in rows:
            ts_label = datetime.fromtimestamp(int(r['timestamp']) / 1000).strftime('%Y-%m-%d %H:%M:%S')
            writer.writerow([
                ts_label,
                r.get('hbm_pct', 0) or 0, r.get('dram_pct', 0) or 0, r.get('ssd_pct', 0) or 0,
                r.get('hbm_used', 0) or 0, r.get('hbm_total', 0) or 0,
                r.get('dram_used', 0) or 0, r.get('dram_total', 0) or 0,
                r.get('ssd_used', 0) or 0, r.get('ssd_total', 0) or 0,
                (r.get('put_req', 0) or 0) + (r.get('put_batch_req', 0) or 0),
                (r.get('put_ok', 0) or 0) + (r.get('put_batch_ok', 0) or 0),
                (r.get('put_fail', 0) or 0) + (r.get('put_batch_fail', 0) or 0),
                (r.get('get_req', 0) or 0) + (r.get('get_batch_req', 0) or 0),
                (r.get('get_ok', 0) or 0) + (r.get('get_batch_ok', 0) or 0),
                (r.get('get_fail', 0) or 0) + (r.get('get_batch_fail', 0) or 0),
                r.get('evict_to_ssd', 0) or 0, r.get('ssd_evict_del', 0) or 0, r.get('mem_evict_del', 0) or 0,
                r.get('rewarm_total', 0) or 0, r.get('rewarm_fail', 0) or 0,
                r.get('key_count', 0) or 0,
            ])

    print(f"Cumulative table: {path}  ({len(rows)} rows)")
    print(f"  -> Open in Excel, select data -> Insert -> Line chart")


if __name__ == '__main__':
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(1)

    csv_path = sys.argv[1]

    window_s = 10
    out_prefix = "analysis"

    i = 1
    while i < len(sys.argv):
        if sys.argv[i] == '--window' and i + 1 < len(sys.argv):
            try:
                window_s = int(sys.argv[i + 1])
                if window_s <= 0:
                    print(f"ERROR: --window must be a positive integer, got: {sys.argv[i + 1]}")
                    sys.exit(1)
            except ValueError:
                print(f"ERROR: --window must be an integer, got: {sys.argv[i + 1]}")
                sys.exit(1)
            i += 2
        elif sys.argv[i] == '--out' and i + 1 < len(sys.argv):
            out_prefix = sys.argv[i + 1]
            i += 2
        else:
            i += 1

    rows = load_csv(csv_path)
    print_summary(rows)

    print()
    generate_window_csv(rows, window_s, out_prefix)
    generate_cumulative_csv(rows, out_prefix)
