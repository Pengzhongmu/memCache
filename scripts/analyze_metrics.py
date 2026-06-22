#!/usr/bin/env python3
"""
MemCache metrics analyzer — text summary + CSV tables + matplotlib charts
Usage:
  python analyze_metrics.py stats.csv                        # print summary + generate CSVs
  python analyze_metrics.py stats.csv --plot                  # cumulative line charts
  python analyze_metrics.py stats.csv --bar                   # per-window bar charts
  python analyze_metrics.py stats.csv --bar --window 5        # bar charts with 5s windows
  python analyze_metrics.py stats.csv --plot --out report.png # save chart to file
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


# ============================================================
# matplotlib charts
# ============================================================

def _check_matplotlib():
    try:
        import matplotlib
        matplotlib.use('Agg')
        import matplotlib.pyplot as plt
        return plt
    except ImportError:
        print("ERROR: matplotlib is required for --plot / --bar. Install: pip install matplotlib")
        sys.exit(1)


def plot_line_charts(rows, out_path=None):
    """Cumulative line charts: capacity%, DRAM bytes, Put, Get, Eviction, Rewarm"""
    plt = _check_matplotlib()
    from datetime import datetime

    ts_ms = [int(r['timestamp']) for r in rows]
    ts = [datetime.fromtimestamp(t / 1000) for t in ts_ms]

    def col(name):
        return [r.get(name, 0) or 0 for r in rows]

    fig, axes = plt.subplots(2, 3, figsize=(18, 10))
    fig.suptitle("MemCache Metrics (Cumulative)", fontsize=14)

    # 1. Capacity usage %
    ax = axes[0][0]
    ax.plot(ts, col('dram_pct'), label='DRAM', linewidth=1.5)
    ax.plot(ts, col('hbm_pct'), label='HBM', linewidth=1.5)
    ssd_pct = col('ssd_pct')
    if any(v > 0 for v in ssd_pct):
        ax.plot(ts, ssd_pct, label='SSD', linewidth=1.5)
    ax.axhline(y=90, color='r', linestyle='--', alpha=0.5, label='evict_high(90%)')
    ax.axhline(y=80, color='orange', linestyle='--', alpha=0.5, label='evict_low(80%)')
    ax.set_title('Capacity Usage %')
    ax.set_ylabel('%')
    ax.legend(fontsize=7)
    ax.grid(True, alpha=0.3)

    # 2. DRAM bytes
    ax = axes[0][1]
    ax.fill_between(ts, col('dram_used'), alpha=0.4, label='DRAM used')
    ax.plot(ts, col('dram_total'), 'k--', linewidth=1, label='DRAM total')
    ax.set_title('DRAM Bytes')
    ax.legend(fontsize=7)
    ax.grid(True, alpha=0.3)

    # 3. Put cumulative
    ax = axes[0][2]
    put_req = [col('put_req')[i] + col('put_batch_req')[i] for i in range(len(ts))]
    put_ok  = [col('put_ok')[i] + col('put_batch_ok')[i] for i in range(len(ts))]
    put_fail = [col('put_fail')[i] + col('put_batch_fail')[i] for i in range(len(ts))]
    ax.plot(ts, put_req, label='put_req', linewidth=1.5, color='blue')
    ax.plot(ts, put_ok, label='put_ok', linewidth=1.5, color='green')
    ax.plot(ts, put_fail, label='put_fail', linewidth=1.0, color='red', alpha=0.6)
    ax.set_title('Put (Alloc) Cumulative')
    ax.legend(fontsize=7)
    ax.grid(True, alpha=0.3)

    # 4. Get cumulative
    ax = axes[1][0]
    get_req = [col('get_req')[i] + col('get_batch_req')[i] for i in range(len(ts))]
    get_ok  = [col('get_ok')[i] + col('get_batch_ok')[i] for i in range(len(ts))]
    get_fail = [col('get_fail')[i] + col('get_batch_fail')[i] for i in range(len(ts))]
    ax.plot(ts, get_req, label='get_req', linewidth=1.5, color='purple')
    ax.plot(ts, get_ok, label='get_ok', linewidth=1.5, color='green')
    ax.plot(ts, get_fail, label='get_fail', linewidth=1.0, color='red', alpha=0.6)
    ax.set_title('Get Cumulative')
    ax.legend(fontsize=7)
    ax.grid(True, alpha=0.3)

    # 5. Eviction stacked area
    ax = axes[1][1]
    e_ssd = col('evict_to_ssd')
    s_del = col('ssd_evict_del')
    m_del = col('mem_evict_del')
    ax.fill_between(ts, e_ssd, alpha=0.5, label='To SSD')
    ax.fill_between(ts, [e_ssd[i] + s_del[i] for i in range(len(ts))], e_ssd, alpha=0.5, label='SSD delete')
    bottom2 = [e_ssd[i] + s_del[i] for i in range(len(ts))]
    ax.fill_between(ts, [bottom2[i] + m_del[i] for i in range(len(ts))], bottom2, alpha=0.5, label='Mem delete')
    ax.set_title('Eviction Breakdown')
    ax.legend(fontsize=7)
    ax.grid(True, alpha=0.3)

    # 6. Rewarm cumulative
    ax = axes[1][2]
    ax.plot(ts, col('rewarm_total'), label='rewarm_ok', linewidth=1.5, color='blue')
    ax.plot(ts, col('rewarm_fail'), label='rewarm_fail', linewidth=1.5, color='red')
    ax.set_title('Rewarm Cumulative')
    ax.legend(fontsize=7)
    ax.grid(True, alpha=0.3)

    import matplotlib.dates as mdates
    for ax_row in axes:
        for a in ax_row:
            a.xaxis.set_major_formatter(mdates.DateFormatter('%H:%M:%S'))
            for label in a.get_xticklabels():
                label.set_rotation(30)
                label.set_fontsize(7)

    plt.tight_layout()
    if out_path:
        plt.savefig(out_path, dpi=150)
        print(f"Chart saved: {out_path}")
    else:
        plt.show()


def plot_bar_charts(rows, window_s, out_path=None):
    """Per-window bar charts: Put, Get, Eviction, Rewarm deltas"""
    plt = _check_matplotlib()
    import numpy as np
    from datetime import datetime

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
        print("WARNING: not enough data for bar charts")
        return

    labels = [datetime.fromtimestamp(ws / 1000).strftime('%H:%M:%S') for ws in window_starts]
    x = np.arange(len(labels))
    width = 0.35

    def wdelta(col, j):
        if j == 0:
            return (buckets[0].get(col, 0) or 0) - (rows[0].get(col, 0) or 0)
        return (buckets[j].get(col, 0) or 0) - (buckets[j-1].get(col, 0) or 0)

    fig, axes = plt.subplots(2, 2, figsize=(18, 10))
    fig.suptitle(f'MemCache Per-{window_s}s Window Stats', fontsize=14)

    # 1. Put
    ax = axes[0][0]
    put_d = [max(0, wdelta('put_req', j) + wdelta('put_batch_req', j)) for j in range(len(labels))]
    put_f = [max(0, wdelta('put_fail', j) + wdelta('put_batch_fail', j)) for j in range(len(labels))]
    ax.bar(x - width/2, put_d, width, label='put_req', color='blue', alpha=0.7)
    ax.bar(x + width/2, put_f, width, label='put_fail', color='red', alpha=0.7)
    ax.set_title(f'Put / {window_s}s window')
    ax.set_xticks(x)
    ax.set_xticklabels(labels, rotation=45, fontsize=6)
    ax.legend(fontsize=7)
    ax.grid(True, alpha=0.3, axis='y')

    # 2. Get
    ax = axes[0][1]
    get_d = [max(0, wdelta('get_req', j) + wdelta('get_batch_req', j)) for j in range(len(labels))]
    get_f = [max(0, wdelta('get_fail', j) + wdelta('get_batch_fail', j)) for j in range(len(labels))]
    ax.bar(x - width/2, get_d, width, label='get_req', color='purple', alpha=0.7)
    ax.bar(x + width/2, get_f, width, label='get_fail', color='red', alpha=0.7)
    ax.set_title(f'Get / {window_s}s window')
    ax.set_xticks(x)
    ax.set_xticklabels(labels, rotation=45, fontsize=6)
    ax.legend(fontsize=7)
    ax.grid(True, alpha=0.3, axis='y')

    # 3. Eviction stacked bars
    ax = axes[1][0]
    e_ssd = [max(0, wdelta('evict_to_ssd', j)) for j in range(len(labels))]
    s_del = [max(0, wdelta('ssd_evict_del', j)) for j in range(len(labels))]
    m_del = [max(0, wdelta('mem_evict_del', j)) for j in range(len(labels))]
    ax.bar(x, e_ssd, width * 1.5, label='To SSD', color='steelblue', alpha=0.8)
    ax.bar(x, s_del, width * 1.5, bottom=e_ssd, label='SSD delete', color='orange', alpha=0.8)
    b2 = [e_ssd[i] + s_del[i] for i in range(len(labels))]
    ax.bar(x, m_del, width * 1.5, bottom=b2, label='Mem delete', color='red', alpha=0.8)
    ax.set_title(f'Eviction / {window_s}s window')
    ax.set_xticks(x)
    ax.set_xticklabels(labels, rotation=45, fontsize=6)
    ax.legend(fontsize=7)
    ax.grid(True, alpha=0.3, axis='y')

    # 4. Rewarm
    ax = axes[1][1]
    rw_d = [max(0, wdelta('rewarm_total', j)) for j in range(len(labels))]
    rw_f = [max(0, wdelta('rewarm_fail', j)) for j in range(len(labels))]
    ax.bar(x - width/2, rw_d, width, label='rewarm_ok', color='blue', alpha=0.7)
    ax.bar(x + width/2, rw_f, width, label='rewarm_fail', color='red', alpha=0.7)
    ax.set_title(f'Rewarm / {window_s}s window')
    ax.set_xticks(x)
    ax.set_xticklabels(labels, rotation=45, fontsize=6)
    ax.legend(fontsize=7)
    ax.grid(True, alpha=0.3, axis='y')

    plt.tight_layout()
    if out_path:
        plt.savefig(out_path, dpi=150)
        print(f"Chart saved: {out_path}")
    else:
        plt.show()


if __name__ == '__main__':
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(1)

    csv_path = sys.argv[1]

    window_s = 10
    out_prefix = "analysis"
    out_path = None

    i = 1
    while i < len(sys.argv):
        a = sys.argv[i]
        if a == '--window' and i + 1 < len(sys.argv):
            try:
                window_s = int(sys.argv[i + 1])
                if window_s <= 0:
                    print(f"ERROR: --window must be a positive integer, got: {sys.argv[i + 1]}")
                    sys.exit(1)
            except ValueError:
                print(f"ERROR: --window must be an integer, got: {sys.argv[i + 1]}")
                sys.exit(1)
            i += 2
        elif a == '--out' and i + 1 < len(sys.argv):
            out_path = sys.argv[i + 1]
            out_prefix = out_path.rsplit('.', 1)[0] if '.' in out_path else out_path
            i += 2
        elif a in ('--plot', '--bar'):
            i += 1
        else:
            i += 1

    rows = load_csv(csv_path)
    print_summary(rows)

    do_plot = '--plot' in sys.argv
    do_bar = '--bar' in sys.argv

    if do_bar:
        print()
        plot_bar_charts(rows, window_s, out_path)
    elif do_plot:
        print()
        plot_line_charts(rows, out_path)
    else:
        print()
        generate_window_csv(rows, window_s, out_prefix)
        generate_cumulative_csv(rows, out_prefix)
