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
        ("  DRAM hit", "get_dram", None, None),
        ("  SSD hit ", "get_ssd", None, None),
        ("GetBatch  ", "get_batch_req", "get_batch_ok", "get_batch_fail"),
    ]
    all_zero = True
    for name, req_col, ok_col, fail_col in ops:
        if ok_col is None and fail_col is None:
            # sub-row: just show the count
            val = delta(req_col)
            print(f"  {name}: {val:>12,d}")
            if val > 0:
                all_zero = False
        else:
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
    rewarm_bytes = delta("rewarm_bytes")
    rewarm_bytes_current = last.get("rewarm_bytes_current", 0) or 0
    rewarm_rate  = rewarm_total / duration_s if duration_s > 0 else 0
    fail_rate    = rewarm_fail / rewarm_total * 100 if rewarm_total > 0 else 0
    bw_mbps      = rewarm_bytes / duration_s / 1048576 if duration_s > 0 else 0
    print(f"  Total rewarms: {rewarm_total:>8,d}  (QPS: {rewarm_rate:.1f})")
    print(f"  Failures:      {rewarm_fail:>8,d}  (failure rate: {fail_rate:.1f}%)")
    print(f"  Data rewarmed: {rewarm_bytes:>12,d} bytes  ({bw_mbps:.1f} MiB/s)")
    print(f"  Current rewarm: {rewarm_bytes_current:>12,d} bytes")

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
            "rewarm_total", "rewarm_fail", "rewarm_bytes",
            "rewarm_bytes_current",
            "get_dram", "get_ssd",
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
                max(0, win_delta('rewarm_bytes', j)),
                max(0, win_delta('rewarm_bytes_current', j)),
                max(0, win_delta('get_dram', j)),
                max(0, win_delta('get_ssd', j)),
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
            "get_dram_total", "get_ssd_total",
            "evict_to_ssd_total", "ssd_evict_del_total", "mem_evict_del_total",
            "rewarm_total", "rewarm_failed_total", "rewarm_bytes_total",
            "rewarm_bytes_current",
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
                r.get('get_dram', 0) or 0, r.get('get_ssd', 0) or 0,
                r.get('evict_to_ssd', 0) or 0, r.get('ssd_evict_del', 0) or 0, r.get('mem_evict_del', 0) or 0,
                r.get('rewarm_total', 0) or 0, r.get('rewarm_fail', 0) or 0,
                r.get('rewarm_bytes', 0) or 0,
                r.get('rewarm_bytes_current', 0) or 0,
                r.get('key_count', 0) or 0,
            ])

    print(f"Cumulative table: {path}  ({len(rows)} rows)")
    print(f"  -> Open in Excel, select data -> Insert -> Line chart")


# ============================================================
# matplotlib charts
# ============================================================

# Metric group definitions: name -> {title, series: [(csv_col, label, color, style), ...]}
# Special style: 'stacked' means fill_between in line mode, stacked bar in bar mode

METRIC_GROUPS = {
    'capacity_pct': {
        'title': 'Capacity Usage %',
        'ylabel': '%',
        'watermarks': [(90, 'r', 'evict_high'), (80, 'orange', 'evict_low')],
        'series': [
            ('dram_pct', 'DRAM', 'tab:blue', 'line'),
            ('hbm_pct', 'HBM', 'tab:orange', 'line'),
            ('ssd_pct', 'SSD', 'tab:green', 'line'),
        ],
    },
    'capacity_bytes': {
        'title': 'Capacity Bytes',
        'ylabel': 'bytes',
        'series': [
            ('dram_used', 'DRAM used', 'tab:blue', 'area'),
            ('dram_total', 'DRAM total', 'black', 'dashed'),
            ('hbm_used', 'HBM used', 'tab:orange', 'line'),
            ('ssd_used', 'SSD used', 'tab:green', 'line'),
        ],
    },
    'put': {
        'title': 'Put (Alloc)',
        'ylabel': 'count',
        'series': [
            ('put_req', 'put_req', 'tab:blue', 'line'),
            ('put_ok', 'put_ok', 'tab:green', 'line'),
            ('put_fail', 'put_fail', 'tab:red', 'line'),
            ('put_batch_req', 'put_batch_req', 'tab:cyan', 'line'),
            ('put_batch_ok', 'put_batch_ok', 'limegreen', 'line'),
            ('put_batch_fail', 'put_batch_fail', 'lightcoral', 'line'),
        ],
    },
    'get': {
        'title': 'Get',
        'ylabel': 'count',
        'series': [
            ('get_req', 'get_req', 'tab:purple', 'line'),
            ('get_ok', 'get_ok', 'tab:green', 'line'),
            ('get_fail', 'get_fail', 'tab:red', 'line'),
            ('get_dram', 'get_dram', 'steelblue', 'line'),
            ('get_ssd', 'get_ssd', 'orange', 'line'),
            ('get_batch_req', 'get_batch_req', 'mediumpurple', 'line'),
            ('get_batch_ok', 'get_batch_ok', 'limegreen', 'line'),
            ('get_batch_fail', 'get_batch_fail', 'lightcoral', 'line'),
        ],
    },
    'eviction': {
        'title': 'Eviction',
        'ylabel': 'count',
        'stacked': True,
        'series': [
            ('evict_to_ssd', 'To SSD', 'steelblue', 'stacked'),
            ('ssd_evict_del', 'SSD delete', 'orange', 'stacked'),
            ('mem_evict_del', 'Mem delete', 'red', 'stacked'),
        ],
    },
    'rewarm': {
        'title': 'Rewarm',
        'ylabel': 'count',
        'series': [
            ('rewarm_total', 'rewarm_ok', 'tab:blue', 'line'),
            ('rewarm_fail', 'rewarm_fail', 'tab:red', 'line'),
        ],
    },
    'rewarm_bytes': {
        'title': 'Rewarm Bytes',
        'ylabel': 'bytes',
        'series': [
            ('rewarm_bytes', 'rewarm_bytes', 'tab:blue', 'area'),
        ],
    },
}


def _check_matplotlib():
    try:
        import matplotlib
        matplotlib.use('Agg')
        import matplotlib.pyplot as plt
        return plt
    except ImportError:
        print("ERROR: matplotlib is required. Install: pip install matplotlib")
        sys.exit(1)


def _rel_seconds(rows):
    t0 = int(rows[0]['timestamp'])
    return [(int(r['timestamp']) - t0) / 1000.0 for r in rows]


def _ensure_col(rows, col_name):
    """Return list of values for col_name, combining single+batch variants if needed"""
    vals = [r.get(col_name, 0) or 0 for r in rows]
    # if series ends with _req/_ok/_fail but the single variant doesn't exist, batch may
    # the dict key is exact match, so this is already handled by the series definition
    return vals


def _build_window_data(rows, window_s):
    """Slice rows into time windows, return (buckets, window_offsets_sec)"""
    ts_ms = [int(r['timestamp']) for r in rows]
    t0 = ts_ms[0]
    window_ms = window_s * 1000

    buckets = []
    window_offsets = []
    next_start = t0

    for i, t in enumerate(ts_ms):
        if t >= next_start:
            buckets.append(rows[i])
            window_offsets.append((next_start - t0) / 1000.0)
            next_start += window_ms
            while t >= next_start:
                buckets.append(rows[i])
                window_offsets.append((next_start - t0) / 1000.0)
                next_start += window_ms

    return buckets, window_offsets


def _wdelta(col, j, rows, buckets):
    if j == 0:
        return (buckets[0].get(col, 0) or 0) - (rows[0].get(col, 0) or 0)
    return (buckets[j].get(col, 0) or 0) - (buckets[j-1].get(col, 0) or 0)


def plot_chart(rows, groups, chart_type, window_s, out_path):
    """Draw one or more metric groups, each in its own subplot."""
    plt = _check_matplotlib()
    import numpy as np
    import math

    n = len(groups)
    cols = min(n, 3)
    rows_n = math.ceil(n / cols)
    figsize = (6 * cols, 4.5 * rows_n)

    fig, axes = plt.subplots(rows_n, cols, figsize=figsize, squeeze=False)
    fig.suptitle("MemCache Metrics", fontsize=14)

    t = _rel_seconds(rows)

    # pre-compute window data if bar mode
    buckets = None
    w_offsets = None
    if chart_type in ('bar', 'stacked_bar'):
        buckets, w_offsets = _build_window_data(rows, window_s)

    for idx, group_name in enumerate(groups):
        ax = axes[idx // cols][idx % cols]
        gdef = METRIC_GROUPS.get(group_name)
        if gdef is None:
            ax.set_title(f"Unknown: {group_name}")
            continue

        is_stacked = gdef.get('stacked', False)

        if chart_type in ('bar', 'stacked_bar'):
            # Bar mode — windowed deltas
            if buckets is None:
                ax.set_title(f"{gdef['title']} — no data")
                continue
            n_win = len(buckets)
            x = np.arange(n_win)
            labels = [f"{off:.0f}s" for off in w_offsets]

            if is_stacked and chart_type == 'stacked_bar':
                bottom = np.zeros(n_win)
                for col_name, label, color, _ in gdef['series']:
                    vals = [max(0, _wdelta(col_name, j, rows, buckets)) for j in range(n_win)]
                    ax.bar(x, vals, 0.8, bottom=bottom, label=label, color=color, alpha=0.8)
                    bottom = bottom + np.array(vals)
            else:
                width = 0.8 / len(gdef['series'])
                for si, (col_name, label, color, _) in enumerate(gdef['series']):
                    vals = [max(0, _wdelta(col_name, j, rows, buckets)) for j in range(n_win)]
                    offset = (si - (len(gdef['series']) - 1) / 2.0) * width
                    ax.bar(x + offset, vals, width, label=label, color=color, alpha=0.7)

            ax.set_xticks(x)
            ax.set_xticklabels(labels, rotation=45, fontsize=6)
        else:
            # Line mode — cumulative
            if is_stacked:
                cumulative = None
                for col_name, label, color, _ in gdef['series']:
                    vals = _ensure_col(rows, col_name)
                    if cumulative is None:
                        ax.fill_between(t, vals, alpha=0.5, label=label, color=color)
                        cumulative = vals
                    else:
                        upper = [cumulative[i] + vals[i] for i in range(len(t))]
                        ax.fill_between(t, upper, cumulative, alpha=0.5, label=label, color=color)
                        cumulative = upper
            else:
                for col_name, label, color, style in gdef['series']:
                    vals = _ensure_col(rows, col_name)
                    if any(v == 0 for v in vals) and label in ('HBM', 'SSD', 'hbm_pct'):
                        continue  # skip zero series
                    if style == 'area':
                        ax.fill_between(t, vals, alpha=0.3, label=label, color=color)
                    elif style == 'dashed':
                        ax.plot(t, vals, '--', linewidth=1, label=label, color=color)
                    else:
                        ax.plot(t, vals, label=label, linewidth=1.5, color=color)

        # watermark lines for capacity_pct
        for level, color, label in gdef.get('watermarks', []):
            ax.axhline(y=level, color=color, linestyle='--', alpha=0.4, label=f'{label}({level}%)')

        ax.set_title(gdef['title'])
        ax.set_xlabel('Time (s)')
        ax.set_ylabel(gdef.get('ylabel', ''))
        ax.legend(fontsize=7)
        ax.grid(True, alpha=0.3)

    # hide unused subplots
    for idx in range(n, rows_n * cols):
        axes[idx // cols][idx % cols].set_visible(False)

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
    chart_groups = []
    chart_type = 'line'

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
        elif a == '--chart' and i + 1 < len(sys.argv):
            chart_groups = [g.strip() for g in sys.argv[i + 1].split(',')]
            i += 2
        elif a == '--type' and i + 1 < len(sys.argv):
            chart_type = sys.argv[i + 1]
            if chart_type not in ('line', 'bar', 'stacked_bar', 'stacked'):
                print(f"ERROR: --type must be line, bar, or stacked_bar, got: {chart_type}")
                sys.exit(1)
            if chart_type == 'stacked':
                chart_type = 'stacked_bar'
            i += 2
        elif a == '--list':
            print("Available chart groups:")
            for name, gdef in METRIC_GROUPS.items():
                series = ', '.join(s[0] for s in gdef['series'])
                print(f"  {name:20s}  {gdef['title']}  [{series}]")
            sys.exit(0)
        elif a == '--plot':
            # shortcut: all groups as line charts
            chart_groups = list(METRIC_GROUPS.keys())
            chart_type = 'line'
            i += 1
        elif a == '--bar':
            # shortcut: request/eviction/rewarm groups as bar charts
            chart_groups = ['put', 'get', 'eviction', 'rewarm', 'rewarm_bytes']
            chart_type = 'bar'
            i += 1
        else:
            i += 1

    rows = load_csv(csv_path)
    print_summary(rows)

    if chart_groups:
        # validate group names
        for g in chart_groups:
            if g not in METRIC_GROUPS:
                print(f"ERROR: unknown chart group: {g}")
                print(f"Available groups: {', '.join(METRIC_GROUPS.keys())}")
                print("Use --list to see details")
                sys.exit(1)
        print()
        plot_chart(rows, chart_groups, chart_type, window_s, out_path)
    else:
        print()
        generate_window_csv(rows, window_s, out_prefix)
        generate_cumulative_csv(rows, out_prefix)
