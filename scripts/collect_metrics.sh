#!/bin/bash
# Collect MemCache /metrics endpoint
# Usage:
#   ./collect_metrics.sh                              # periodic collection to CSV (default 1s)
#   ./collect_metrics.sh --once                       # one-shot snapshot
#   ./collect_metrics.sh --watch                      # live dashboard
#   ./collect_metrics.sh --interval 2 --output my.csv # custom params

# --- pre-flight ---
check_deps() {
    local missing=""
    command -v curl >/dev/null 2>&1 || missing="$missing curl"
    command -v bc >/dev/null 2>&1   || missing="$missing bc"
    command -v awk >/dev/null 2>&1  || missing="$missing awk"
    if [ -n "$missing" ]; then
        echo "ERROR: missing dependencies:$missing" >&2
        exit 1
    fi
}
check_deps

# --- defaults ---
MODE="collect"
METRICS_URL="http://127.0.0.1:8000/metrics"
INTERVAL="1"
OUTPUT="stats.csv"
CURL_TIMEOUT=5
MAX_CONSEC_FAILS=10

usage() {
    echo "Usage: $0 [MODE] [OPTIONS]"
    echo ""
    echo "Modes:"
    echo "  --once              one-shot snapshot"
    echo "  --watch             live dashboard"
    echo "  (default)           periodic collection to CSV"
    echo ""
    echo "Options:"
    echo "  --url, -u <URL>     metrics endpoint (default http://127.0.0.1:8000/metrics)"
    echo "  --interval, -i <s>  collection interval in seconds (default 1)"
    echo "  --output, -o <file> output CSV path (default stats.csv)"
    echo "  --timeout <s>       curl timeout in seconds (default 5)"
    echo "  --max-fail <n>      max consecutive failures before exit (default 10)"
    echo "  --help, -h          show this help"
    echo ""
    echo "Examples:"
    echo "  $0                                    # collect every 1s to stats.csv"
    echo "  $0 --once                             # one-shot snapshot"
    echo "  $0 --watch -i 2                       # live dashboard, 2s refresh"
    echo "  $0 -i 0.5 -o /tmp/s.csv               # 0.5s interval, output to /tmp"
    echo "  $0 --url http://10.0.0.1:8000/metrics # remote endpoint"
    exit 0
}

# --- parse args ---
while [ $# -gt 0 ]; do
    case "$1" in
        --once)   MODE="once"; shift ;;
        --watch)  MODE="watch"; shift ;;
        --url|-u)       METRICS_URL="$2";    shift 2 ;;
        --interval|-i)  INTERVAL="$2";        shift 2 ;;
        --output|-o)    OUTPUT="$2";          shift 2 ;;
        --timeout)      CURL_TIMEOUT="$2";    shift 2 ;;
        --max-fail)     MAX_CONSEC_FAILS="$2"; shift 2 ;;
        --help|-h)      usage ;;
        *) echo "ERROR: unknown option: $1 (use --help)" >&2; exit 1 ;;
    esac
done

# validate interval is a positive number
if ! echo "$INTERVAL" | grep -qE '^[0-9]+\.?[0-9]*$' || [ "$(echo "$INTERVAL <= 0" | bc 2>/dev/null)" = "1" ]; then
    echo "ERROR: interval must be a positive number, got: $INTERVAL" >&2
    exit 1
fi

# --- parse helpers ---
parse_metric() {
    echo "$DATA" | grep "^${1} " | awk '{print $2}' | head -1
}
parse_labeled_metric() {
    echo "$DATA" | grep "^${1}{.*${2}" | awk '{print $2}' | head -1
}
# extract all rank-labeled values for a metric: "0:v0 1:v1 ..."
parse_per_rank() {
    echo "$DATA" | grep "^${1}{rank=" | sed 's/.*rank="\([^"]*\)"} \([^ ]*\)/\1:\2/' | sort -t: -k1 -n | tr '\n' ' '
}
# extract per-rank segment usage for a medium: "0:used/total 1:used/total ..."
parse_segment_by_rank() {
    local medium="$1"
    echo "$DATA" | grep "^memcache_segment_allocated_bytes{segment=\"rank-" | grep "\-$medium\"" \
        | sed 's/.*rank-\([0-9]*\)-.*} \([0-9]*\)/\1:\2/' | sort -t: -k1 -n | tr '\n' ' '
}
parse_segment_cap_by_rank() {
    local medium="$1"
    echo "$DATA" | grep "^memcache_segment_capacity_bytes{segment=\"rank-" | grep "\-$medium\"" \
        | sed 's/.*rank-\([0-9]*\)-.*} \([0-9]*\)/\1:\2/' | sort -t: -k1 -n | tr '\n' ' '
}
calc_pct() {
    if [ "$2" = "0" ] || [ -z "$2" ] || [ -z "$1" ]; then echo "0"; else echo "scale=2; $1 * 100 / $2" | bc; fi
}
fmt_bytes() {
    local b=$1
    if [ -z "$b" ] || [ "$b" = "0" ]; then echo "0"; return; fi
    if [ "$b" -ge 1073741824 ]; then echo "$(echo "scale=1; $b/1073741824" | bc)G";
    elif [ "$b" -ge 1048576 ]; then echo "$(echo "scale=1; $b/1048576" | bc)M";
    elif [ "$b" -ge 1024 ]; then echo "$(echo "scale=1; $b/1024" | bc)K";
    else echo "${b}B"; fi
}

# --- fetch ---
fetch_data() {
    DATA=$(curl -s --connect-timeout "$CURL_TIMEOUT" --max-time "$CURL_TIMEOUT" "$METRICS_URL" 2>&1)
    local curl_rc=$?
    if [ $curl_rc -ne 0 ]; then
        echo "ERROR: curl $METRICS_URL failed (rc=$curl_rc)" >&2
        return 1
    fi
    if [ -z "$DATA" ]; then
        echo "ERROR: curl $METRICS_URL returned empty response" >&2
        return 1
    fi
    if ! echo "$DATA" | grep -q "^memcache_"; then
        echo "ERROR: response from $METRICS_URL contains no memcache_ metrics (service not running or wrong address?)" >&2
        return 1
    fi

    HBM_TOTAL=$(parse_labeled_metric "memcache_total_capacity_bytes" 'medium="hbm"')
    HBM_USED=$(parse_labeled_metric "memcache_allocated_bytes" 'medium="hbm"')
    HBM_PCT=$(calc_pct "$HBM_USED" "$HBM_TOTAL")
    DRAM_TOTAL=$(parse_labeled_metric "memcache_total_capacity_bytes" 'medium="dram"')
    DRAM_USED=$(parse_labeled_metric "memcache_allocated_bytes" 'medium="dram"')
    DRAM_PCT=$(calc_pct "$DRAM_USED" "$DRAM_TOTAL")
    SSD_TOTAL=$(parse_labeled_metric "memcache_total_capacity_bytes" 'medium="ssd"')
    SSD_USED=$(parse_labeled_metric "memcache_allocated_bytes" 'medium="ssd"')
    SSD_PCT=$(calc_pct "$SSD_USED" "$SSD_TOTAL")

    # per-rank capacity
    HBM_CAP_RANK=$(parse_segment_cap_by_rank "hbm")
    HBM_USED_RANK=$(parse_segment_by_rank "hbm")
    DRAM_CAP_RANK=$(parse_segment_cap_by_rank "dram")
    DRAM_USED_RANK=$(parse_segment_by_rank "dram")
    SSD_CAP_RANK=$(parse_segment_cap_by_rank "ssd")
    SSD_USED_RANK=$(parse_segment_by_rank "ssd")

    PUT_REQ=$(parse_metric "memcache_alloc_requests_total")
    PUT_OK=$(parse_metric "memcache_alloc_successes_total")
    PUT_FAIL=$(parse_metric "memcache_alloc_failures_total")
    PUT_BATCH_REQ=$(parse_metric "memcache_batch_alloc_requests_total")
    PUT_BATCH_OK=$(parse_metric "memcache_batch_alloc_successes_total")
    PUT_BATCH_FAIL=$(parse_metric "memcache_batch_alloc_failures_total")

    GET_REQ=$(parse_metric "memcache_get_requests_total")
    GET_OK=$(parse_metric "memcache_get_successes_total")
    GET_FAIL=$(parse_metric "memcache_get_failures_total")
    GET_BATCH_REQ=$(parse_metric "memcache_batch_get_requests_total")
    GET_BATCH_OK=$(parse_metric "memcache_batch_get_successes_total")
    GET_BATCH_FAIL=$(parse_metric "memcache_batch_get_failures_total")
    GET_DRAM=$(parse_metric "memcache_get_dram_total")
    GET_SSD=$(parse_metric "memcache_get_ssd_total")

    # REST API per-rank (from registry)
    ALLOC_REQ_RANK=$(parse_per_rank "memcache_alloc_requests_total")
    ALLOC_OK_RANK=$(parse_per_rank "memcache_alloc_successes_total")
    ALLOC_FAIL_RANK=$(parse_per_rank "memcache_alloc_failures_total")
    BALLOC_REQ_RANK=$(parse_per_rank "memcache_batch_alloc_requests_total")
    BALLOC_OK_RANK=$(parse_per_rank "memcache_batch_alloc_successes_total")
    BALLOC_FAIL_RANK=$(parse_per_rank "memcache_batch_alloc_failures_total")
    GET_REQ_RANK=$(parse_per_rank "memcache_get_requests_total")
    GET_OK_RANK=$(parse_per_rank "memcache_get_successes_total")
    GET_FAIL_RANK=$(parse_per_rank "memcache_get_failures_total")
    BGET_REQ_RANK=$(parse_per_rank "memcache_batch_get_requests_total")
    BGET_OK_RANK=$(parse_per_rank "memcache_batch_get_successes_total")
    BGET_FAIL_RANK=$(parse_per_rank "memcache_batch_get_failures_total")
    REMOVE_REQ_RANK=$(parse_per_rank "memcache_remove_requests_total")
    REMOVE_OK_RANK=$(parse_per_rank "memcache_remove_successes_total")
    REMOVE_FAIL_RANK=$(parse_per_rank "memcache_remove_failures_total")

    EVICT_TOTAL=$(parse_metric "memcache_evict_operations_total")
    EVICT_TO_SSD=$(parse_metric "memcache_evict_to_ssd_total")
    SSD_EVICT_DEL=$(parse_metric "memcache_ssd_evict_delete_total")
    MEM_EVICT_DEL=$(parse_metric "memcache_mem_evict_delete_total")

    REWARM_TOTAL=$(parse_metric "memcache_rewarm_total")
    REWARM_FAIL=$(parse_metric "memcache_rewarm_failed_total")
    REWARM_BYTES=$(parse_metric "memcache_rewarm_bytes_total")
    REWARM_BYTES_CURRENT=$(parse_metric "memcache_rewarm_bytes_current")
    KEY_COUNT=$(parse_metric "memcache_stored_keys")

    # per-rank counters
    EVICT_PER_RANK=$(parse_per_rank "memcache_evict_operations_total")
    EVICT_SSD_PER_RANK=$(parse_per_rank "memcache_evict_to_ssd_total")
    SSD_DEL_PER_RANK=$(parse_per_rank "memcache_ssd_evict_delete_total")
    MEM_DEL_PER_RANK=$(parse_per_rank "memcache_mem_evict_delete_total")
    GET_DRAM_PER_RANK=$(parse_per_rank "memcache_get_dram_total")
    GET_SSD_PER_RANK=$(parse_per_rank "memcache_get_ssd_total")
    REWARM_PER_RANK=$(parse_per_rank "memcache_rewarm_total")
    REWARM_FAIL_PER_RANK=$(parse_per_rank "memcache_rewarm_failed_total")
    REWARM_BYTES_PER_RANK=$(parse_per_rank "memcache_rewarm_bytes_total")
    REWARM_BYTES_CUR_PER_RANK=$(parse_per_rank "memcache_rewarm_bytes_current")

    return 0
}

# extract value for a specific rank from "0:v0 1:v1 ..." pairs
get_rank_val() {
    echo "$1" | tr ' ' '\n' | grep "^${2}:" | cut -d: -f2-
}
# collect all unique ranks from multiple per-rank pair strings
get_ranks() {
    echo "$*" | tr ' ' '\n' | cut -d: -f1 | sort -n -u | tr '\n' ' '
}

# print per-rank rows for capacity (used + cap + pct)
print_cap_rank_rows() {
    local used_pairs="$1"
    local cap_pairs="$2"
    local ranks=$(get_ranks "$used_pairs" "$cap_pairs")
    for r in $ranks; do
        local u=$(get_rank_val "$used_pairs" "$r")
        local c=$(get_rank_val "$cap_pairs" "$r")
        local p=$(calc_pct "${u:-0}" "${c:-0}")
        printf "    rank%-4s %10s %10s %7s%%\n" "$r" "$(fmt_bytes ${u:-0})" "$(fmt_bytes ${c:-0})" "$p"
    done
}

# print per-rank rows for request counters (req / ok / fail)
print_req_rank_rows() {
    local req_pairs="$1"
    local ok_pairs="$2"
    local fail_pairs="$3"
    local ranks=$(get_ranks "$req_pairs" "$ok_pairs" "$fail_pairs")
    for r in $ranks; do
        local rv=$(get_rank_val "$req_pairs" "$r")
        local ov=$(get_rank_val "$ok_pairs" "$r")
        local fv=$(get_rank_val "$fail_pairs" "$r")
        printf "    rank%-4s %10s %10s %10s\n" "$r" "${rv:-0}" "${ov:-0}" "${fv:-0}"
    done
}

# print per-rank rows for a single counter value
print_single_rank_rows() {
    local pairs="$1"
    for pair in $pairs; do
        local r="${pair%%:*}"
        local v="${pair#*:}"
        printf "      rank%-2s %10s\n" "$r" "$v"
    done
}

# print per-rank rows for a byte-formatted value
print_bytes_rank_rows() {
    local pairs="$1"
    for pair in $pairs; do
        local r="${pair%%:*}"
        local v="${pair#*:}"
        printf "    rank%-4s %10s\n" "$r" "$(fmt_bytes "$v")"
    done
}

# print a line of N dashes
dashes() {
    printf '%*s' "$1" '' | tr ' ' '-'
}

# print two blocks side-by-side via paste
side_by_side() {
    local left="$1" right="$2" w="$3"
    paste -d '|' <(echo "$left") <(echo "$right") | while IFS='|' read -r l r; do
        printf "%-${w}s    %s\n" "$l" "$r"
    done
}

# --- section builders (output to stdout, caller captures) ---
build_cap_section() {
    local has_rank="$1"
    if [ -n "$has_rank" ]; then
        printf "  %-6s %10s %10s %7s\n" "MEDIUM" "USED" "TOTAL" "USAGE%"
        printf "  %-6s %10s %10s %7s%%\n" "HBM"  "$(fmt_bytes $HBM_USED)"  "$(fmt_bytes $HBM_TOTAL)"  "$HBM_PCT"
        print_cap_rank_rows "$HBM_USED_RANK" "$HBM_CAP_RANK"
        echo ""
        printf "  %-6s %10s %10s %7s%%\n" "DRAM" "$(fmt_bytes $DRAM_USED)" "$(fmt_bytes $DRAM_TOTAL)" "$DRAM_PCT"
        print_cap_rank_rows "$DRAM_USED_RANK" "$DRAM_CAP_RANK"
        echo ""
        printf "  %-6s %10s %10s %7s%%\n" "SSD"  "$(fmt_bytes $SSD_USED)"  "$(fmt_bytes $SSD_TOTAL)"  "$SSD_PCT"
        print_cap_rank_rows "$SSD_USED_RANK" "$SSD_CAP_RANK"
        echo ""
        printf "  %-6s %10s\n" "Keys" "$KEY_COUNT"
    else
        printf "  %-6s %10s %10s %10s\n" "MEDIUM" "USED" "TOTAL" "USAGE%"
        printf "  %-6s %10s %10s %9s%%\n" "HBM"  "$(fmt_bytes $HBM_USED)"  "$(fmt_bytes $HBM_TOTAL)"  "$HBM_PCT"
        printf "  %-6s %10s %10s %9s%%\n" "DRAM" "$(fmt_bytes $DRAM_USED)" "$(fmt_bytes $DRAM_TOTAL)" "$DRAM_PCT"
        printf "  %-6s %10s %10s %9s%%\n" "SSD"  "$(fmt_bytes $SSD_USED)"  "$(fmt_bytes $SSD_TOTAL)"  "$SSD_PCT"
        printf "  %-6s %10s\n" "Keys" "$KEY_COUNT"
    fi
}

build_req_section() {
    local has_rank="$1"
    if [ -n "$has_rank" ]; then
        printf "  %-10s %10s %10s %10s\n" "OPERATION" "REQUEST" "OK" "FAIL"
        printf "  %-10s %10s %10s %10s\n" "Put"       "$PUT_REQ"       "$PUT_OK"       "$PUT_FAIL"
        print_req_rank_rows "$ALLOC_REQ_RANK" "$ALLOC_OK_RANK" "$ALLOC_FAIL_RANK"
        echo ""
        printf "  %-10s %10s %10s %10s\n" "PutBatch"   "$PUT_BATCH_REQ" "$PUT_BATCH_OK" "$PUT_BATCH_FAIL"
        print_req_rank_rows "$BALLOC_REQ_RANK" "$BALLOC_OK_RANK" "$BALLOC_FAIL_RANK"
        echo ""
        printf "  %-10s %10s %10s %10s\n" "Get"       "$GET_REQ"       "$GET_OK"       "$GET_FAIL"
        print_req_rank_rows "$GET_REQ_RANK" "$GET_OK_RANK" "$GET_FAIL_RANK"
        printf "  %-10s %10s\n"           "  DRAM"    "$GET_DRAM"
        print_single_rank_rows "$GET_DRAM_PER_RANK"
        printf "  %-10s %10s\n"           "  SSD"     "$GET_SSD"
        print_single_rank_rows "$GET_SSD_PER_RANK"
        echo ""
        printf "  %-10s %10s %10s %10s\n" "GetBatch"   "$GET_BATCH_REQ" "$GET_BATCH_OK" "$GET_BATCH_FAIL"
        print_req_rank_rows "$BGET_REQ_RANK" "$BGET_OK_RANK" "$BGET_FAIL_RANK"
        echo ""
        printf "  %-10s %10s %10s %10s\n" "Remove"     "$REMOVE_REQ"   "$REMOVE_OK"     "$REMOVE_FAIL"
        print_req_rank_rows "$REMOVE_REQ_RANK" "$REMOVE_OK_RANK" "$REMOVE_FAIL_RANK"
    else
        printf "  %-10s %10s %10s %10s\n" "OPERATION" "REQUEST" "OK" "FAIL"
        printf "  %-10s %10s %10s %10s\n" "Put"       "$PUT_REQ"       "$PUT_OK"       "$PUT_FAIL"
        printf "  %-10s %10s %10s %10s\n" "PutBatch"   "$PUT_BATCH_REQ" "$PUT_BATCH_OK" "$PUT_BATCH_FAIL"
        printf "  %-10s %10s %10s %10s\n" "Get"       "$GET_REQ"       "$GET_OK"       "$GET_FAIL"
        printf "  %-10s %10s\n"           "  DRAM"    "$GET_DRAM"
        printf "  %-10s %10s\n"           "  SSD"     "$GET_SSD"
        printf "  %-10s %10s %10s %10s\n" "GetBatch"   "$GET_BATCH_REQ" "$GET_BATCH_OK" "$GET_BATCH_FAIL"
        printf "  %-10s %10s %10s %10s\n" "Remove"     "$REMOVE_REQ"   "$REMOVE_OK"     "$REMOVE_FAIL"
    fi
}

build_evict_section() {
    local has_rank="$1"
    if [ -n "$has_rank" ]; then
        printf "  %-12s %10s\n" "Total"      "$EVICT_TOTAL"
        print_single_rank_rows "$EVICT_PER_RANK"
        echo ""
        printf "  %-12s %10s\n" "To SSD"     "$EVICT_TO_SSD"
        print_single_rank_rows "$EVICT_SSD_PER_RANK"
        echo ""
        printf "  %-12s %10s\n" "SSD delete" "$SSD_EVICT_DEL"
        print_single_rank_rows "$SSD_DEL_PER_RANK"
        echo ""
        printf "  %-12s %10s\n" "Mem delete" "$MEM_EVICT_DEL"
        print_single_rank_rows "$MEM_DEL_PER_RANK"
    else
        printf "  %-12s %10s\n" "Total"      "$EVICT_TOTAL"
        printf "  %-12s %10s\n" "To SSD"     "$EVICT_TO_SSD"
        printf "  %-12s %10s\n" "SSD delete" "$SSD_EVICT_DEL"
        printf "  %-12s %10s\n" "Mem delete" "$MEM_EVICT_DEL"
    fi
}

build_rewarm_section() {
    local has_rank="$1"
    if [ -n "$has_rank" ]; then
        printf "  %-14s %10s\n" "Total"          "$REWARM_TOTAL"
        print_single_rank_rows "$REWARM_PER_RANK"
        echo ""
        printf "  %-14s %10s\n" "Failed"         "$REWARM_FAIL"
        print_single_rank_rows "$REWARM_FAIL_PER_RANK"
        echo ""
        printf "  %-14s %10s\n" "Bytes (total)"  "$(fmt_bytes $REWARM_BYTES)"
        print_bytes_rank_rows "$REWARM_BYTES_PER_RANK"
        echo ""
        printf "  %-14s %10s\n" "Bytes (now)"    "$(fmt_bytes $REWARM_BYTES_CURRENT)"
        print_bytes_rank_rows "$REWARM_BYTES_CUR_PER_RANK"
    else
        printf "  %-14s %10s\n" "Total"          "$REWARM_TOTAL"
        printf "  %-14s %10s\n" "Failed"         "$REWARM_FAIL"
        printf "  %-14s %10s\n" "Bytes (total)"  "$(fmt_bytes $REWARM_BYTES)"
        printf "  %-14s %10s\n" "Bytes (now)"    "$(fmt_bytes $REWARM_BYTES_CURRENT)"
    fi
}

# --- snapshot ---
print_snapshot() {
    local TS=$(date '+%Y-%m-%d %H:%M:%S')
    local HAS_RANK=""
    # Check any per-rank data, not just segment data
    [ -n "$HBM_USED_RANK" ] && HAS_RANK=1
    [ -n "$ALLOC_REQ_RANK" ] && HAS_RANK=1
    [ -n "$EVICT_PER_RANK" ] && HAS_RANK=1
    [ -n "$REWARM_PER_RANK" ] && HAS_RANK=1

    local cap_out req_out evict_out rewarm_out
    cap_out=$(build_cap_section "$HAS_RANK")
    req_out=$(build_req_section "$HAS_RANK")
    evict_out=$(build_evict_section "$HAS_RANK")
    rewarm_out=$(build_rewarm_section "$HAS_RANK")

    local cap_label req_label evict_label rewarm_label
    cap_label="Capacity"
    req_label="Requests"
    evict_label="Eviction"
    rewarm_label="Rewarm"

    local left_w=44 right_w=48

    echo "========== MemCache Snapshot | $TS =========="
    echo ""

    # helper: "-- dashes label dashes --" centered in exact width
    centered_header() {
        local label="$1" width="$2"
        local total_dash=$((width - ${#label} - 6))
        local left_d=$((total_dash / 2))
        local right_d=$((total_dash - left_d))
        printf -- "--%s %s %s--" "$(dashes $left_d)" "$label" "$(dashes $right_d)"
    }

    # top row: Capacity | Requests
    printf "  %s    %s\n" \
        "$(centered_header "$cap_label" "$left_w")" \
        "$(centered_header "$req_label" "$right_w")"
    side_by_side "$cap_out" "$req_out" "$left_w"
    echo ""

    # bottom row: Eviction | Rewarm
    printf "  %s    %s\n" \
        "$(centered_header "$evict_label" "$left_w")" \
        "$(centered_header "$rewarm_label" "$right_w")"
    side_by_side "$evict_out" "$rewarm_out" "$left_w"
    echo ""
}

# --- CSV line ---
csv_line() {
    local TS=$(date +%s%3N 2>/dev/null || echo $(($(date +%s) * 1000)))
    echo "$TS,$HBM_TOTAL,$HBM_USED,$HBM_PCT,$DRAM_TOTAL,$DRAM_USED,$DRAM_PCT,$SSD_TOTAL,$SSD_USED,$SSD_PCT,$PUT_REQ,$PUT_OK,$PUT_FAIL,$PUT_BATCH_REQ,$PUT_BATCH_OK,$PUT_BATCH_FAIL,$GET_REQ,$GET_OK,$GET_FAIL,$GET_DRAM,$GET_SSD,$GET_BATCH_REQ,$GET_BATCH_OK,$GET_BATCH_FAIL,$EVICT_TOTAL,$EVICT_TO_SSD,$SSD_EVICT_DEL,$MEM_EVICT_DEL,$REWARM_TOTAL,$REWARM_FAIL,$REWARM_BYTES,$REWARM_BYTES_CURRENT,$KEY_COUNT"
}

die_with_hint() {
    echo ""
    echo "Troubleshooting:" >&2
    echo "  1. Check MetaService is running: ps aux | grep memcache" >&2
    echo "  2. Verify the HTTP port is correct: curl $METRICS_URL" >&2
    echo "  3. If remote, check firewall/security group allows the port" >&2
    exit 1
}

# ============================================================
case "$MODE" in

once)
    if ! fetch_data; then
        die_with_hint
    fi
    print_snapshot
    ;;

watch)
    echo "Live dashboard: $METRICS_URL  (Ctrl+C to exit)"
    HEADER="timestamp,hbm_total,hbm_used,hbm_pct,dram_total,dram_used,dram_pct,ssd_total,ssd_used,ssd_pct,put_req,put_ok,put_fail,put_batch_req,put_batch_ok,put_batch_fail,get_req,get_ok,get_fail,get_dram,get_ssd,get_batch_req,get_batch_ok,get_batch_fail,evict_total,evict_to_ssd,ssd_evict_del,mem_evict_del,rewarm_total,rewarm_fail,rewarm_bytes,rewarm_bytes_current,key_count"
    echo "$HEADER" > "$OUTPUT"
    echo "Saving data to: $OUTPUT"
    _running=1
    trap '_running=0' INT TERM
    fail_count=0
    while [ $_running -eq 1 ]; do
        if fetch_data; then
            fail_count=0
            csv_line >> "$OUTPUT"
        else
            fail_count=$((fail_count + 1))
            if [ $fail_count -ge $MAX_CONSEC_FAILS ]; then
                echo "${MAX_CONSEC_FAILS} consecutive failures, exiting" >&2
                die_with_hint
            fi
        fi
        clear 2>/dev/null || true
        print_snapshot
        _tick=0.1
        _waited=0
        while [ $_running -eq 1 ] && [ "$(echo "$_waited < $INTERVAL" | bc 2>/dev/null)" = "1" ]; do
            sleep $_tick
            _waited=$(echo "$_waited + $_tick" | bc 2>/dev/null)
        done
    done
    echo "Dashboard exited. Data saved to: $OUTPUT"
    ;;

collect)
    OUTPUT_DIR=$(dirname "$OUTPUT")
    if [ ! -d "$OUTPUT_DIR" ]; then
        echo "ERROR: output directory does not exist: $OUTPUT_DIR" >&2
        exit 1
    fi
    if ! touch "$OUTPUT" 2>/dev/null; then
        echo "ERROR: cannot write to output file: $OUTPUT" >&2
        exit 1
    fi

    HEADER="timestamp,hbm_total,hbm_used,hbm_pct,dram_total,dram_used,dram_pct,ssd_total,ssd_used,ssd_pct,put_req,put_ok,put_fail,put_batch_req,put_batch_ok,put_batch_fail,get_req,get_ok,get_fail,get_dram,get_ssd,get_batch_req,get_batch_ok,get_batch_fail,evict_total,evict_to_ssd,ssd_evict_del,mem_evict_del,rewarm_total,rewarm_fail,rewarm_bytes,rewarm_bytes_current,key_count"
    echo "$HEADER" > "$OUTPUT"

    echo "Collecting: $METRICS_URL  interval=${INTERVAL}s -> $OUTPUT"
    echo "Ctrl+C to stop, then: python analyze_metrics.py $OUTPUT"

    _running=1
    trap '_running=0' INT TERM
    fail_count=0
    line_count=0
    while [ $_running -eq 1 ]; do
        if fetch_data; then
            fail_count=0
            csv_line >> "$OUTPUT"
            line_count=$((line_count + 1))
        else
            fail_count=$((fail_count + 1))
            if [ $fail_count -ge $MAX_CONSEC_FAILS ]; then
                echo "$(date '+%Y-%m-%d %H:%M:%S') ${MAX_CONSEC_FAILS} consecutive failures, exiting (collected $line_count rows)" >&2
                exit 1
            fi
        fi
        _tick=0.1
        _waited=0
        while [ $_running -eq 1 ] && [ "$(echo "$_waited < $INTERVAL" | bc 2>/dev/null)" = "1" ]; do
            sleep $_tick
            _waited=$(echo "$_waited + $_tick" | bc 2>/dev/null)
        done
    done
    echo ""
    echo "Stopped. Collected $line_count data rows. File: $OUTPUT"
    ;;

esac
