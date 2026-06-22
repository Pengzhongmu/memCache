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

    EVICT_TOTAL=$(parse_metric "memcache_evict_operations_total")
    EVICT_TO_SSD=$(parse_metric "memcache_evict_to_ssd_total")
    SSD_EVICT_DEL=$(parse_metric "memcache_ssd_evict_delete_total")
    MEM_EVICT_DEL=$(parse_metric "memcache_mem_evict_delete_total")

    REWARM_TOTAL=$(parse_metric "memcache_rewarm_total")
    REWARM_FAIL=$(parse_metric "memcache_rewarm_failed_total")
    REWARM_BYTES=$(parse_metric "memcache_rewarm_bytes_total")
    KEY_COUNT=$(parse_metric "memcache_stored_keys")

    return 0
}

# --- snapshot ---
print_snapshot() {
    local TS=$(date '+%Y-%m-%d %H:%M:%S')
    echo "========== MemCache Snapshot | $TS =========="
    echo ""
    echo "  ---------------- Capacity ----------------"
    printf "  %-8s %10s %10s %10s\n" "MEDIUM" "USED" "TOTAL" "USAGE%"
    printf "  %-8s %10s %10s %9s%%\n" "HBM"  "$(fmt_bytes $HBM_USED)"  "$(fmt_bytes $HBM_TOTAL)"  "$HBM_PCT"
    printf "  %-8s %10s %10s %9s%%\n" "DRAM" "$(fmt_bytes $DRAM_USED)" "$(fmt_bytes $DRAM_TOTAL)" "$DRAM_PCT"
    printf "  %-8s %10s %10s %9s%%\n" "SSD"  "$(fmt_bytes $SSD_USED)"  "$(fmt_bytes $SSD_TOTAL)"  "$SSD_PCT"
    printf "  %-8s %10s\n" "Keys" "$KEY_COUNT"
    echo ""
    echo "  ---------------- Requests ----------------"
    printf "  %-10s %10s %10s %10s\n" "OPERATION" "REQUEST" "OK" "FAIL"
    printf "  %-10s %10s %10s %10s\n" "Put"       "$PUT_REQ"       "$PUT_OK"       "$PUT_FAIL"
    printf "  %-10s %10s %10s %10s\n" "PutBatch"   "$PUT_BATCH_REQ" "$PUT_BATCH_OK" "$PUT_BATCH_FAIL"
    printf "  %-10s %10s %10s %10s\n" "Get"       "$GET_REQ"       "$GET_OK"       "$GET_FAIL"
    printf "  %-10s %10s\n"           "  DRAM"    "$GET_DRAM"
    printf "  %-10s %10s\n"           "  SSD"     "$GET_SSD"
    printf "  %-10s %10s %10s %10s\n" "GetBatch"   "$GET_BATCH_REQ" "$GET_BATCH_OK" "$GET_BATCH_FAIL"
    echo ""
    echo "  -------- Eviction --------"
    printf "  %-12s %10s\n" "Total"     "$EVICT_TOTAL"
    printf "  %-12s %10s\n" "To SSD"     "$EVICT_TO_SSD"
    printf "  %-12s %10s\n" "SSD delete" "$SSD_EVICT_DEL"
    printf "  %-12s %10s\n" "Mem delete" "$MEM_EVICT_DEL"
    echo ""
    echo "  -------- Rewarm ----------"
    printf "  %-12s %10s\n" "Total"     "$REWARM_TOTAL"
    printf "  %-12s %10s\n" "Failed"    "$REWARM_FAIL"
    printf "  %-12s %10s\n" "Bytes"     "$(fmt_bytes $REWARM_BYTES)"
    echo ""
}

# --- CSV line ---
csv_line() {
    local TS=$(date +%s%3N 2>/dev/null || echo $(($(date +%s) * 1000)))
    echo "$TS,$HBM_TOTAL,$HBM_USED,$HBM_PCT,$DRAM_TOTAL,$DRAM_USED,$DRAM_PCT,$SSD_TOTAL,$SSD_USED,$SSD_PCT,$PUT_REQ,$PUT_OK,$PUT_FAIL,$PUT_BATCH_REQ,$PUT_BATCH_OK,$PUT_BATCH_FAIL,$GET_REQ,$GET_OK,$GET_FAIL,$GET_DRAM,$GET_SSD,$GET_BATCH_REQ,$GET_BATCH_OK,$GET_BATCH_FAIL,$EVICT_TOTAL,$EVICT_TO_SSD,$SSD_EVICT_DEL,$MEM_EVICT_DEL,$REWARM_TOTAL,$REWARM_FAIL,$REWARM_BYTES,$KEY_COUNT"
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
    _running=1
    trap '_running=0' INT TERM
    fail_count=0
    while [ $_running -eq 1 ]; do
        if fetch_data; then
            fail_count=0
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
    echo "Dashboard exited"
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

    HEADER="timestamp,hbm_total,hbm_used,hbm_pct,dram_total,dram_used,dram_pct,ssd_total,ssd_used,ssd_pct,put_req,put_ok,put_fail,put_batch_req,put_batch_ok,put_batch_fail,get_req,get_ok,get_fail,get_dram,get_ssd,get_batch_req,get_batch_ok,get_batch_fail,evict_total,evict_to_ssd,ssd_evict_del,mem_evict_del,rewarm_total,rewarm_fail,rewarm_bytes,key_count"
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
