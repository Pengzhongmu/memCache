#!/usr/bin/env python3
# coding=utf-8
# Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
# MemCache_Hybrid is licensed under Mulan PSL v2.
# You can use this software according to the terms and conditions of the Mulan PSL v2.
# You may obtain a copy of Mulan PSL v2 at:
#          http://license.coscl.org.cn/MulanPSL2
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
# EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
# MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
# See the Mulan PSL v2 for more details.

"""Python port of the C++ cluster resilience example."""

import ctypes
import errno
import multiprocessing
import os
import signal
import sys
import time
from dataclasses import dataclass, field
from multiprocessing.connection import wait
from typing import List, Optional, Tuple


INIT_TIMEOUT_SEC = 60
CHILD_MAX_HOLD_SEC = 120
SIGTERM_WAIT_SEC = 1
PUT_GET_INTERVAL_SEC = 5
PROBE_KEY_PREFIX = "cluster_resilience_probe"
PROTOCOL_CONFIG_KEY = "ock.mmc.local_service.protocol"
TRACE_POINT_CONFIG_PREFIX = "/tmp/mf_failpoints_"

ERR_CHILD_SETUP = -4
ERR_CREATE_OBJECT_STORE = -2
ERR_PIPE_CLOSED = -3

ROUND_SUCCESS = "success"
ROUND_FAILED = "failed"
ROUND_INTERRUPTED = "interrupted"

RESTART_MODE_FULL = "full"
RESTART_MODE_REINIT = "reinit"

CMD_INIT = "init"
CMD_PROBE = "probe"
CMD_TEARDOWN = "teardown"
CMD_EXIT = "exit"

PARENT_EXIT_SIGNAL = 0
PARENT_PID = -1

TRACE_POINT_CONFIG_SOURCE_PATH = ""
TRACE_POINT_CONFIG_CONTENT = ""
TRACE_POINT_CONFIG_ENABLED = False


@dataclass
class TimingStats:
    count: int = 0
    sum_ms: float = 0.0
    min_ms: float = float("inf")
    max_ms: float = 0.0


@dataclass
class GlobalStats:
    init_stats: TimingStats = field(default_factory=TimingStats)
    teardown_stats: TimingStats = field(default_factory=TimingStats)


@dataclass
class FullChildProcess:
    process: multiprocessing.Process
    read_conn: object
    device_id: int
    result_received: bool = False
    result: Tuple[int, int] = (0, ERR_PIPE_CLOSED)
    exit_reported: bool = False


@dataclass
class ReinitChildProcess:
    process: multiprocessing.Process
    read_conn: object
    write_conn: object
    device_id: int


G_STATS = GlobalStats()


def log_info(message: str) -> None:
    print(f"[INFO] {message}", flush=True)


def log_error(message: str) -> None:
    print(f"[ERROR] {message}", file=sys.stderr, flush=True)


def trim_string(value: str) -> str:
    return value.strip()


def get_trace_point_config_path(pid: int) -> str:
    return f"{TRACE_POINT_CONFIG_PREFIX}{pid}.conf"


def remove_trace_point_config_file(pid: int) -> None:
    if pid <= 0:
        return
    try:
        os.remove(get_trace_point_config_path(pid))
    except FileNotFoundError:
        pass
    except OSError:
        pass


def initialize_trace_point_config(config_path: Optional[str]) -> Tuple[bool, str]:
    global TRACE_POINT_CONFIG_SOURCE_PATH
    global TRACE_POINT_CONFIG_CONTENT
    global TRACE_POINT_CONFIG_ENABLED

    TRACE_POINT_CONFIG_SOURCE_PATH = ""
    TRACE_POINT_CONFIG_CONTENT = ""
    TRACE_POINT_CONFIG_ENABLED = False

    if config_path is None:
        return True, ""

    trimmed_path = trim_string(config_path)
    if not trimmed_path:
        return True, ""

    try:
        with open(trimmed_path, "r", encoding="utf-8") as input_file:
            content = input_file.read()
    except OSError:
        return False, f"Failed to open trace point config file: {trimmed_path}"

    TRACE_POINT_CONFIG_SOURCE_PATH = trimmed_path
    TRACE_POINT_CONFIG_CONTENT = content
    TRACE_POINT_CONFIG_ENABLED = True
    return True, ""


def prepare_trace_point_config_for_pid(
    pid: int, enable_fault_injection: bool, source_path: str, content: str, enabled: bool
) -> bool:
    config_path = get_trace_point_config_path(pid)
    if not enable_fault_injection:
        remove_trace_point_config_file(pid)
        return True

    if not enabled:
        return True

    if not content:
        remove_trace_point_config_file(pid)
        return True

    try:
        with open(config_path, "w", encoding="utf-8") as output_file:
            output_file.write(content)
            output_file.flush()
    except OSError:
        log_error(f"Child PID={pid} failed to open trace point config {config_path}")
        return False

    log_info(f"Child PID={pid} copied trace point config from {source_path} to {config_path}")
    return True


def update_stats(stats: TimingStats, elapsed_ms: float) -> None:
    stats.count += 1
    stats.sum_ms += elapsed_ms
    stats.min_ms = min(stats.min_ms, elapsed_ms)
    stats.max_ms = max(stats.max_ms, elapsed_ms)


def print_stats(restart_mode: str) -> None:
    log_info("========== Timing Statistics ==========")

    if G_STATS.init_stats.count > 0:
        avg_ms = G_STATS.init_stats.sum_ms / G_STATS.init_stats.count
        log_info(
            f"Init: count={G_STATS.init_stats.count}, avg={avg_ms}ms, min={G_STATS.init_stats.min_ms}ms, "
            f"max={G_STATS.init_stats.max_ms}ms, total={G_STATS.init_stats.sum_ms}ms"
        )
    else:
        log_info("Init: no data collected")

    if restart_mode == RESTART_MODE_REINIT:
        if G_STATS.teardown_stats.count > 0:
            avg_ms = G_STATS.teardown_stats.sum_ms / G_STATS.teardown_stats.count
            log_info(
                f"TearDown: count={G_STATS.teardown_stats.count}, avg={avg_ms}ms, "
                f"min={G_STATS.teardown_stats.min_ms}ms, max={G_STATS.teardown_stats.max_ms}ms, "
                f"total={G_STATS.teardown_stats.sum_ms}ms"
            )
        else:
            log_info("TearDown: no data collected")

    log_info("========================================")


def parent_signal_handler(signal_number: int, _frame) -> None:
    global PARENT_EXIT_SIGNAL
    if PARENT_EXIT_SIGNAL == 0:
        PARENT_EXIT_SIGNAL = signal_number


def parent_exit_requested() -> bool:
    return PARENT_EXIT_SIGNAL != 0


def register_parent_signal_handlers() -> bool:
    global PARENT_PID

    PARENT_PID = os.getpid()
    signal_numbers = [signal.SIGINT, signal.SIGTERM]
    if hasattr(signal, "SIGHUP"):
        signal_numbers.append(signal.SIGHUP)

    try:
        for signal_number in signal_numbers:
            signal.signal(signal_number, parent_signal_handler)
    except (OSError, ValueError):
        return False

    return True


def restore_child_signal_handlers() -> None:
    signal_numbers = [signal.SIGINT, signal.SIGTERM]
    if hasattr(signal, "SIGHUP"):
        signal_numbers.append(signal.SIGHUP)

    for signal_number in signal_numbers:
        signal.signal(signal_number, signal.SIG_DFL)


def sleep_with_parent_exit_check(sleep_sec: float) -> bool:
    deadline = time.monotonic() + sleep_sec
    while time.monotonic() < deadline:
        if parent_exit_requested():
            return False
        time.sleep(max(0.0, min(1.0, deadline - time.monotonic())))
    return not parent_exit_requested()


def re_raise_parent_exit_signal() -> None:
    global PARENT_EXIT_SIGNAL

    if not parent_exit_requested():
        return

    signal_number = PARENT_EXIT_SIGNAL
    PARENT_EXIT_SIGNAL = 0
    signal.signal(signal_number, signal.SIG_DFL)
    os.kill(os.getpid(), signal_number)


def print_usage(program_name: str) -> None:
    print(
        f"Usage: {program_name} <processCount> <deviceIdStart> <loopCount> <sleepSec> "
        f"<restartMode> [tracePointConfigPath]\n"
        "  processCount  : positive integer, number of child processes per round\n"
        "  deviceIdStart : non-negative integer, starting device ID\n"
        "  loopCount     : positive integer, number of rounds to execute\n"
        "  sleepSec      : non-negative integer, seconds to sleep after successful round\n"
        "  restartMode   : 'full' (kill and re-fork) or 'reinit' (TearDown and re-Init)\n"
        "  tracePointConfigPath : optional TracePoint config file copied before child Init\n",
        file=sys.stderr,
        flush=True,
    )


def parse_restart_mode(value: str) -> Optional[str]:
    if value == RESTART_MODE_FULL:
        return RESTART_MODE_FULL
    if value == RESTART_MODE_REINIT:
        return RESTART_MODE_REINIT
    return None


def parse_uint32(value: str, allow_zero: bool) -> Optional[int]:
    if value is None or value == "":
        return None
    if not value.isdigit():
        return None

    parsed = int(value)
    if parsed > 0xFFFFFFFF:
        return None
    if not allow_zero and parsed == 0:
        return None
    return parsed


def validate_local_config() -> bool:
    config_path = os.getenv("MMC_LOCAL_CONFIG_PATH", "")
    if not config_path:
        log_error("MMC_LOCAL_CONFIG_PATH is not set.")
        return False

    try:
        with open(config_path, "r", encoding="utf-8") as input_file:
            lines = input_file.readlines()
    except OSError:
        log_error(f"Failed to open MMC_LOCAL_CONFIG_PATH: {config_path}")
        return False

    protocol_value = ""
    protocol_found = False
    for line in lines:
        comment_pos = line.find("#")
        if comment_pos != -1:
            line = line[:comment_pos]

        line = trim_string(line)
        if not line or "=" not in line:
            continue

        key, value = line.split("=", 1)
        key = trim_string(key)
        value = trim_string(value)
        if key == PROTOCOL_CONFIG_KEY:
            protocol_value = value
            protocol_found = True

    if not protocol_found:
        log_info(
            f"Config {config_path} does not contain {PROTOCOL_CONFIG_KEY}; continue with the configured defaults."
        )
        return True

    log_info(f"Detected local protocol '{protocol_value}' from {config_path}")
    return True


def get_current_time_ms() -> float:
    return time.monotonic() * 1000.0


def send_result(write_conn: object, success: int, error_code: int) -> None:
    try:
        write_conn.send((success, error_code))
    except (BrokenPipeError, EOFError, OSError):
        pass


def set_parent_death_signal(parent_pid: int) -> bool:
    if not sys.platform.startswith("linux"):
        return True

    libc = ctypes.CDLL(None, use_errno=True)
    prctl = libc.prctl
    prctl.argtypes = [ctypes.c_int, ctypes.c_ulong, ctypes.c_ulong, ctypes.c_ulong, ctypes.c_ulong]
    prctl.restype = ctypes.c_int

    pr_set_pdeathsig = 1
    if prctl(pr_set_pdeathsig, signal.SIGTERM, 0, 0, 0) != 0:
        err = ctypes.get_errno()
        log_error(f"Child PID={os.getpid()} failed to set parent-death signal: {os.strerror(err)}")
        return False

    if os.getppid() != parent_pid:
        log_error(f"Child PID={os.getpid()} detected parent already exited before init")
        return False

    return True


def create_object_store():
    try:
        from memcache_hybrid import DistributedObjectStore
    except Exception as exc:
        log_error(f"Child PID={os.getpid()} failed to import DistributedObjectStore: {exc}")
        return None

    try:
        return DistributedObjectStore()
    except Exception as exc:
        log_error(f"Child PID={os.getpid()} failed to create ObjectStore: {exc}")
        return None


def init_store(store, device_id: int) -> int:
    try:
        return store.init(device_id)
    except Exception as exc:
        log_error(f"Child PID={os.getpid()} Init raised exception (deviceId={device_id}): {exc}")
        return -1


def build_probe_key(device_id: int) -> str:
    return f"{PROBE_KEY_PREFIX}_{os.getpid()}_{device_id}"


def build_probe_payload(device_id: int, probe_index: int) -> bytes:
    return f"pid={os.getpid()},deviceId={device_id},probeIndex={probe_index}".encode("utf-8")


def run_put_get_probe(store, device_id: int, probe_index: int, phase: str) -> int:
    key = build_probe_key(device_id)
    payload = build_probe_payload(device_id, probe_index)

    try:
        store.remove(key)
    except Exception:
        pass

    try:
        put_ret = store.put(key, payload)
    except Exception as exc:
        log_error(
            f"Child PID={os.getpid()} {phase} put raised exception "
            f"(deviceId={device_id}, key={key}): {exc}"
        )
        return -1

    if put_ret != 0:
        log_error(
            f"Child PID={os.getpid()} {phase} put failed "
            f"(deviceId={device_id}, key={key}, error={put_ret})"
        )
        return put_ret

    try:
        get_data = store.get(key)
    except Exception as exc:
        log_error(
            f"Child PID={os.getpid()} {phase} get raised exception "
            f"(deviceId={device_id}, key={key}): {exc}"
        )
        return -1

    if get_data != payload:
        log_error(
            f"Child PID={os.getpid()} {phase} get data mismatch "
            f"(deviceId={device_id}, key={key}, expectedLen={len(payload)}, actualLen={len(get_data)})"
        )
        return -1

    log_info(
        f"Child PID={os.getpid()} {phase} put/get success "
        f"(deviceId={device_id}, key={key}, size={len(payload)})"
    )
    return 0


def full_child_main(
    device_id: int,
    enable_fault_injection: bool,
    write_conn: object,
    requested_hold_sec: int,
    parent_pid: int,
    trace_source_path: str,
    trace_content: str,
    trace_enabled: bool,
) -> None:
    restore_child_signal_handlers()
    store = None

    try:
        if not set_parent_death_signal(parent_pid):
            send_result(write_conn, 0, ERR_CHILD_SETUP)
            return

        store = create_object_store()
        if store is None:
            send_result(write_conn, 0, ERR_CREATE_OBJECT_STORE)
            return

        if not prepare_trace_point_config_for_pid(
            os.getpid(), enable_fault_injection, trace_source_path, trace_content, trace_enabled
        ):
            send_result(write_conn, 0, ERR_CHILD_SETUP)
            return

        init_ret = init_store(store, device_id)
        if init_ret != 0:
            log_error(f"Child PID={os.getpid()} Init failed (deviceId={device_id}, error={init_ret})")
            send_result(write_conn, 0, init_ret)
            return

        log_info(f"Child PID={os.getpid()} Init success (deviceId={device_id})")
        initial_probe_ret = run_put_get_probe(store, device_id, 0, "Initial")
        if initial_probe_ret != 0:
            send_result(write_conn, 0, initial_probe_ret)
            return
        send_result(write_conn, 1, 0)
    finally:
        try:
            write_conn.close()
        except OSError:
            pass

    try:
        max_hold_sec = max(CHILD_MAX_HOLD_SEC, requested_hold_sec + PUT_GET_INTERVAL_SEC + SIGTERM_WAIT_SEC)
        log_info(
            f"Child PID={os.getpid()} will stay alive for up to {max_hold_sec} seconds unless terminated earlier by parent"
        )
        start_time = time.monotonic()
        deadline = start_time + max_hold_sec
        next_probe_time = start_time + PUT_GET_INTERVAL_SEC
        probe_index = 1
        while time.monotonic() < deadline:
            now = time.monotonic()
            sleep_deadline = min(deadline, next_probe_time)
            time.sleep(max(0.0, min(1.0, sleep_deadline - now)))
            if time.monotonic() < next_probe_time:
                continue

            probe_ret = run_put_get_probe(store, device_id, probe_index, "Periodic")
            if probe_ret != 0:
                log_error(
                    f"Child PID={os.getpid()} periodic put/get probe failed "
                    f"(deviceId={device_id}, error={probe_ret}); exiting child"
                )
                raise SystemExit(1)
            probe_index += 1
            next_probe_time += PUT_GET_INTERVAL_SEC
        log_info(f"Child PID={os.getpid()} reached max hold time and will exit")
    finally:
        if store is not None:
            try:
                store.close()
            except Exception:
                pass


def close_connection(conn: object) -> None:
    try:
        conn.close()
    except OSError:
        pass


def terminate_children(children: List[FullChildProcess]) -> None:
    for child in children:
        close_connection(child.read_conn)
        if child.process.is_alive():
            child.process.terminate()

    time.sleep(SIGTERM_WAIT_SEC)

    for child in children:
        child.process.join(timeout=0.0)
        if child.process.is_alive():
            child.process.kill()
            child.process.join()
        remove_trace_point_config_file(child.process.pid or -1)
        try:
            child.process.close()
        except ValueError:
            pass


def monitor_full_children_during_hold(children: List[FullChildProcess], sleep_sec: int) -> Tuple[bool, int]:
    deadline = time.monotonic() + sleep_sec
    failed_count = 0

    while time.monotonic() < deadline:
        if parent_exit_requested():
            return False, failed_count

        for child in children:
            child.process.join(timeout=0.0)
            if child.process.is_alive() or child.exit_reported:
                continue

            child.exit_reported = True
            failed_count += 1
            log_error(
                f"Child PID={child.process.pid} exited before the hold window ended "
                f"(deviceId={child.device_id}, exitcode={child.process.exitcode})"
            )

        if failed_count > 0:
            return True, failed_count

        time.sleep(max(0.0, min(1.0, deadline - time.monotonic())))

    return True, 0


def run_round(
    round_index: int,
    total_rounds: int,
    process_count: int,
    device_id_start: int,
    sleep_sec: int,
    ctx: multiprocessing.context.BaseContext,
) -> str:
    if parent_exit_requested():
        log_error(f"Round {round_index + 1}/{total_rounds} skipped because parent termination was requested")
        return ROUND_INTERRUPTED

    log_info(f"========== Round {round_index + 1}/{total_rounds} started ==========")
    log_info(
        f"Forking {process_count} child processes (deviceId: {device_id_start} to "
        f"{device_id_start + process_count - 1})"
    )

    init_start_ms = get_current_time_ms()
    children: List[FullChildProcess] = []
    fork_failed = False
    interrupted_by_parent = False

    for index in range(process_count):
        if parent_exit_requested():
            interrupted_by_parent = True
            fork_failed = True
            break

        device_id = device_id_start + index
        read_conn, write_conn = ctx.Pipe(duplex=False)
        process = ctx.Process(
            target=full_child_main,
            args=(
                device_id,
                index == 0,
                write_conn,
                sleep_sec,
                PARENT_PID,
                TRACE_POINT_CONFIG_SOURCE_PATH,
                TRACE_POINT_CONFIG_CONTENT,
                TRACE_POINT_CONFIG_ENABLED,
            ),
        )

        try:
            process.start()
        except Exception as exc:
            log_error(f"Failed to fork child {index}: {exc}")
            close_connection(read_conn)
            close_connection(write_conn)
            fork_failed = True
            break
        finally:
            close_connection(write_conn)

        children.append(FullChildProcess(process=process, read_conn=read_conn, device_id=device_id))
        log_info(f"Child PID={process.pid} assigned deviceId={device_id}")

    if fork_failed:
        terminate_children(children)
        if interrupted_by_parent or parent_exit_requested():
            log_error(f"Round {round_index + 1}/{total_rounds}: interrupted before all child processes were forked")
        else:
            log_error(f"Round {round_index + 1}/{total_rounds}: FAILED (fork error)")
        log_info(f"========== Round {round_index + 1}/{total_rounds} finished ==========")
        return ROUND_INTERRUPTED if interrupted_by_parent or parent_exit_requested() else ROUND_FAILED

    pending = {child.read_conn: child for child in children}
    results_received = 0
    success_count = 0
    fail_count = 0

    while results_received < process_count:
        if parent_exit_requested():
            log_error("Parent termination signal received while waiting for child init results")
            break

        try:
            ready = wait(list(pending.keys()), timeout=INIT_TIMEOUT_SEC)
        except OSError as exc:
            if exc.errno == errno.EINTR:
                if parent_exit_requested():
                    log_error("Parent termination signal received while waiting for child init results")
                    break
                continue
            log_error(f"wait() failed: {exc}")
            break
        if not ready:
            log_error("Timeout waiting for child processes")
            break

        for conn in ready:
            child = pending.pop(conn, None)
            if child is None:
                continue

            try:
                result = conn.recv()
            except EOFError:
                child.result = (0, ERR_PIPE_CLOSED)
                fail_count += 1
                log_error(f"Child PID={child.process.pid} pipe closed unexpectedly")
            except Exception as exc:
                child.result = (0, ERR_PIPE_CLOSED)
                fail_count += 1
                log_error(f"Child PID={child.process.pid} pipe error: {exc}")
            else:
                child.result = result
                if result[0] != 0:
                    success_count += 1
                else:
                    fail_count += 1
                    log_error(f"Child PID={child.process.pid} reported error={result[1]}")
            child.result_received = True
            results_received += 1
            close_connection(conn)

    unreported = process_count - results_received
    if unreported > 0:
        fail_count += unreported
        log_error(f"{unreported} child process(es) did not report results (timeout or error)")

    init_elapsed_ms = get_current_time_ms() - init_start_ms
    round_success = fail_count == 0
    if round_success:
        update_stats(G_STATS.init_stats, init_elapsed_ms)
        log_info(
            f"All child processes initialized successfully and passed initial put/get. "
            f"Holding for {sleep_sec} seconds before termination."
        )
        hold_completed, hold_fail_count = monitor_full_children_during_hold(children, sleep_sec)
        if not hold_completed:
            log_error("Parent termination signal received during success hold window")
        elif hold_fail_count > 0:
            round_success = False
            fail_count += hold_fail_count

    terminate_children(children)

    if parent_exit_requested():
        log_error(f"Round {round_index + 1}/{total_rounds}: interrupted by parent termination signal")
        log_info(f"========== Round {round_index + 1}/{total_rounds} finished ==========")
        return ROUND_INTERRUPTED

    if round_success:
        log_info(
            f"Round {round_index + 1}/{total_rounds}: SUCCESS "
            f"({process_count}/{process_count} processes completed Init and put/get checks)"
        )
    else:
        log_error(f"Round {round_index + 1}/{total_rounds}: FAILED ({fail_count}/{process_count} processes failed)")

    log_info(f"========== Round {round_index + 1}/{total_rounds} finished ==========")
    return ROUND_SUCCESS if round_success else ROUND_FAILED


def reinit_child_main(
    device_id: int,
    enable_fault_injection: bool,
    read_conn: object,
    write_conn: object,
    parent_pid: int,
    trace_source_path: str,
    trace_content: str,
    trace_enabled: bool,
) -> None:
    restore_child_signal_handlers()

    initialized = False
    store = None
    probe_index = 0

    try:
        if not set_parent_death_signal(parent_pid):
            send_result(write_conn, 0, ERR_CHILD_SETUP)
            return

        while True:
            try:
                cmd = read_conn.recv()
            except EOFError:
                log_error(f"Child PID={os.getpid()} failed to read command from parent")
                break

            if cmd == CMD_EXIT:
                log_info(f"Child PID={os.getpid()} received EXIT command")
                break

            if cmd == CMD_INIT:
                if store is None:
                    store = create_object_store()
                    if store is None:
                        send_result(write_conn, 0, ERR_CREATE_OBJECT_STORE)
                        continue

                if not prepare_trace_point_config_for_pid(
                    os.getpid(), enable_fault_injection, trace_source_path, trace_content, trace_enabled
                ):
                    send_result(write_conn, 0, ERR_CHILD_SETUP)
                    continue

                init_ret = init_store(store, device_id)
                if init_ret != 0:
                    log_error(f"Child PID={os.getpid()} Init failed (deviceId={device_id}, error={init_ret})")
                    send_result(write_conn, 0, init_ret)
                    continue

                log_info(f"Child PID={os.getpid()} Init success (deviceId={device_id})")
                initialized = True
                probe_index = 0
                initial_probe_ret = run_put_get_probe(store, device_id, probe_index, "Initial")
                if initial_probe_ret != 0:
                    try:
                        store.close()
                    except Exception:
                        pass
                    store = None
                    initialized = False
                    send_result(write_conn, 0, initial_probe_ret)
                    continue
                probe_index += 1
                send_result(write_conn, 1, 0)
                continue

            if cmd == CMD_PROBE:
                if not initialized or store is None:
                    log_error(f"Child PID={os.getpid()} received PROBE before Init success")
                    send_result(write_conn, 0, ERR_CHILD_SETUP)
                    continue

                probe_ret = run_put_get_probe(store, device_id, probe_index, "Periodic")
                if probe_ret != 0:
                    send_result(write_conn, 0, probe_ret)
                    continue

                probe_index += 1
                send_result(write_conn, 1, 0)
                continue

            if cmd == CMD_TEARDOWN:
                if initialized and store is not None:
                    try:
                        store.close()
                    except Exception as exc:
                        log_error(f"Child PID={os.getpid()} TearDown raised exception (deviceId={device_id}): {exc}")
                    store = None
                    initialized = False
                    probe_index = 0
                    log_info(f"Child PID={os.getpid()} TearDown complete (deviceId={device_id})")
                send_result(write_conn, 1, 0)
    finally:
        if initialized and store is not None:
            try:
                store.close()
            except Exception:
                pass
        close_connection(read_conn)
        close_connection(write_conn)


def terminate_reinit_children(children: List[ReinitChildProcess]) -> None:
    for child in children:
        if child.process.is_alive():
            try:
                child.write_conn.send(CMD_EXIT)
            except (BrokenPipeError, EOFError, OSError):
                pass

    time.sleep(SIGTERM_WAIT_SEC)

    for child in children:
        close_connection(child.read_conn)
        close_connection(child.write_conn)
        child.process.join(timeout=0.0)
        if child.process.is_alive():
            child.process.terminate()
            time.sleep(SIGTERM_WAIT_SEC)
            child.process.join(timeout=0.0)
            if child.process.is_alive():
                child.process.kill()
                child.process.join()
        remove_trace_point_config_file(child.process.pid or -1)
        try:
            child.process.close()
        except ValueError:
            pass


def start_reinit_children(
    ctx: multiprocessing.context.BaseContext, process_count: int, device_id_start: int
) -> Optional[List[ReinitChildProcess]]:
    children: List[ReinitChildProcess] = []
    for index in range(process_count):
        if parent_exit_requested():
            terminate_reinit_children(children)
            return None

        child_read_conn, parent_write_conn = ctx.Pipe(duplex=False)
        parent_read_conn, child_write_conn = ctx.Pipe(duplex=False)
        device_id = device_id_start + index
        process = ctx.Process(
            target=reinit_child_main,
            args=(
                device_id,
                index == 0,
                child_read_conn,
                child_write_conn,
                PARENT_PID,
                TRACE_POINT_CONFIG_SOURCE_PATH,
                TRACE_POINT_CONFIG_CONTENT,
                TRACE_POINT_CONFIG_ENABLED,
            ),
        )

        try:
            process.start()
        except Exception as exc:
            log_error(f"Failed to fork child {index}: {exc}")
            close_connection(child_read_conn)
            close_connection(parent_write_conn)
            close_connection(parent_read_conn)
            close_connection(child_write_conn)
            terminate_reinit_children(children)
            return None
        finally:
            close_connection(child_read_conn)
            close_connection(child_write_conn)

        children.append(
            ReinitChildProcess(
                process=process,
                read_conn=parent_read_conn,
                write_conn=parent_write_conn,
                device_id=device_id,
            )
        )
        log_info(f"Child PID={process.pid} assigned deviceId={device_id}")

    return children


def restart_reinit_children(
    ctx: multiprocessing.context.BaseContext, children: List[ReinitChildProcess], process_count: int, device_id_start: int, reason: str
) -> Optional[List[ReinitChildProcess]]:
    terminate_reinit_children(children)
    if parent_exit_requested():
        return None

    log_info(f"Restarting all child processes after {reason}")
    restarted = start_reinit_children(ctx, process_count, device_id_start)
    if restarted is None:
        log_error(f"Failed to re-fork all children after {reason}")
        return None

    return restarted


def send_command_to_all(children: List[ReinitChildProcess], cmd: str) -> bool:
    all_success = True
    for child in children:
        if not child.process.is_alive():
            log_error(f"Failed to send command to child PID={child.process.pid}")
            all_success = False
            continue
        try:
            child.write_conn.send(cmd)
        except (BrokenPipeError, EOFError, OSError):
            log_error(f"Failed to send command to child PID={child.process.pid}")
            all_success = False
    return all_success


def wait_for_all_results(children: List[ReinitChildProcess]) -> Tuple[bool, int, int]:
    pending = {child.read_conn: child for child in children}
    success_count = 0
    fail_count = 0

    while pending:
        if parent_exit_requested():
            return False, success_count, fail_count

        try:
            ready = wait(list(pending.keys()), timeout=INIT_TIMEOUT_SEC)
        except OSError as exc:
            if exc.errno == errno.EINTR:
                if parent_exit_requested():
                    return False, success_count, fail_count
                continue
            log_error(f"wait() failed: {exc}")
            return False, success_count, fail_count
        if not ready:
            log_error("Timeout waiting for child results")
            fail_count += len(pending)
            return False, success_count, fail_count

        for conn in ready:
            child = pending.pop(conn, None)
            if child is None:
                continue

            try:
                result = conn.recv()
            except EOFError:
                fail_count += 1
                log_error(f"Child PID={child.process.pid} pipe read error")
            except Exception as exc:
                fail_count += 1
                log_error(f"Child PID={child.process.pid} pipe read error: {exc}")
            else:
                if result[0] != 0:
                    success_count += 1
                else:
                    fail_count += 1
                    log_error(f"Child PID={child.process.pid} reported error={result[1]}")

    return True, success_count, fail_count


def run_reinit_periodic_probes(children: List[ReinitChildProcess], sleep_sec: int) -> str:
    if sleep_sec <= 0:
        return ROUND_SUCCESS

    start_time = time.monotonic()
    deadline = start_time + sleep_sec
    next_probe_time = start_time + PUT_GET_INTERVAL_SEC
    probe_round = 0

    while next_probe_time <= deadline:
        if not sleep_with_parent_exit_check(max(0.0, next_probe_time - time.monotonic())):
            return ROUND_INTERRUPTED

        probe_round += 1
        log_info(f"Starting periodic put/get probe {probe_round} during hold window")
        if not send_command_to_all(children, CMD_PROBE):
            return ROUND_FAILED

        wait_ok, success_count, fail_count = wait_for_all_results(children)
        if not wait_ok:
            return ROUND_INTERRUPTED if parent_exit_requested() else ROUND_FAILED
        if fail_count > 0:
            log_error(
                f"Periodic put/get probe {probe_round} FAILED "
                f"({fail_count}/{len(children)} processes failed)"
            )
            return ROUND_FAILED

        log_info(
            f"Periodic put/get probe {probe_round} SUCCESS "
            f"({success_count}/{len(children)} processes passed)"
        )
        next_probe_time += PUT_GET_INTERVAL_SEC

    if not sleep_with_parent_exit_check(max(0.0, deadline - time.monotonic())):
        return ROUND_INTERRUPTED

    return ROUND_SUCCESS


def run_reinit_mode(
    loop_count: int,
    process_count: int,
    device_id_start: int,
    sleep_sec: int,
    ctx: multiprocessing.context.BaseContext,
) -> Tuple[str, int, int]:
    success_rounds = 0
    failed_rounds = 0

    log_info(f"========== Starting REINIT mode with {loop_count} rounds ==========")
    log_info(
        f"Forking {process_count} child processes (deviceId: {device_id_start} to "
        f"{device_id_start + process_count - 1})"
    )

    children = start_reinit_children(ctx, process_count, device_id_start)
    if children is None:
        log_error("Failed to fork all children in REINIT mode")
        return (ROUND_INTERRUPTED if parent_exit_requested() else ROUND_FAILED, success_rounds, failed_rounds)

    for round_index in range(loop_count):
        if parent_exit_requested():
            terminate_reinit_children(children)
            log_error("REINIT mode interrupted by parent termination signal")
            return ROUND_INTERRUPTED, success_rounds, failed_rounds

        log_info(f"========== Round {round_index + 1}/{loop_count} started ==========")

        init_start_ms = get_current_time_ms()
        if not send_command_to_all(children, CMD_INIT):
            terminate_reinit_children(children)
            failed_rounds += 1
            return ROUND_FAILED, success_rounds, failed_rounds

        wait_ok, success_count, fail_count = wait_for_all_results(children)
        if not wait_ok:
            terminate_reinit_children(children)
            if parent_exit_requested():
                return ROUND_INTERRUPTED, success_rounds, failed_rounds
            failed_rounds += 1
            log_error(f"Round {round_index + 1}/{loop_count}: FAILED")
            restarted = restart_reinit_children(ctx, children, process_count, device_id_start, "Init-stage failure")
            log_info(f"========== Round {round_index + 1}/{loop_count} finished ==========")
            if restarted is None:
                return ROUND_INTERRUPTED if parent_exit_requested() else ROUND_FAILED, success_rounds, failed_rounds
            children = restarted
            continue

        init_elapsed_ms = get_current_time_ms() - init_start_ms
        round_success = fail_count == 0
        if round_success:
            update_stats(G_STATS.init_stats, init_elapsed_ms)
            log_info(
                f"All child processes initialized successfully and passed initial put/get. "
                f"Holding for {sleep_sec} seconds."
            )
            hold_result = run_reinit_periodic_probes(children, sleep_sec)
            if hold_result == ROUND_INTERRUPTED:
                terminate_reinit_children(children)
                log_error("Parent termination signal received during success hold window")
                return ROUND_INTERRUPTED, success_rounds, failed_rounds
            if hold_result == ROUND_FAILED:
                failed_rounds += 1
                log_error(f"Round {round_index + 1}/{loop_count}: FAILED (periodic put/get failure)")
                restarted = restart_reinit_children(
                    ctx, children, process_count, device_id_start, "Periodic put/get failure"
                )
                log_info(f"========== Round {round_index + 1}/{loop_count} finished ==========")
                if restarted is None:
                    return ROUND_INTERRUPTED if parent_exit_requested() else ROUND_FAILED, success_rounds, failed_rounds
                children = restarted
                continue

            teardown_start_ms = get_current_time_ms()
            if not send_command_to_all(children, CMD_TEARDOWN):
                terminate_reinit_children(children)
                failed_rounds += 1
                return ROUND_FAILED, success_rounds, failed_rounds

            teardown_ok, _, _ = wait_for_all_results(children)
            if not teardown_ok:
                terminate_reinit_children(children)
                if parent_exit_requested():
                    return ROUND_INTERRUPTED, success_rounds, failed_rounds
                failed_rounds += 1
                log_error(f"Round {round_index + 1}/{loop_count}: FAILED (TearDown timeout)")
                restarted = restart_reinit_children(ctx, children, process_count, device_id_start, "TearDown-stage failure")
                log_info(f"========== Round {round_index + 1}/{loop_count} finished ==========")
                if restarted is None:
                    return ROUND_INTERRUPTED if parent_exit_requested() else ROUND_FAILED, success_rounds, failed_rounds
                children = restarted
                continue

            teardown_elapsed_ms = get_current_time_ms() - teardown_start_ms
            update_stats(G_STATS.teardown_stats, teardown_elapsed_ms)
            success_rounds += 1
            log_info(
                f"Round {round_index + 1}/{loop_count}: SUCCESS "
                f"({process_count}/{process_count} processes completed Init, put/get probes, and TearDown)"
            )
        else:
            failed_rounds += 1
            log_error(
                f"Round {round_index + 1}/{loop_count}: FAILED "
                f"({fail_count}/{process_count} processes failed Init or initial put/get)"
            )
            restarted = restart_reinit_children(
                ctx, children, process_count, device_id_start, "Init or initial put/get failure"
            )
            log_info(f"========== Round {round_index + 1}/{loop_count} finished ==========")
            if restarted is None:
                return ROUND_INTERRUPTED if parent_exit_requested() else ROUND_FAILED, success_rounds, failed_rounds
            children = restarted
            continue

        log_info(f"========== Round {round_index + 1}/{loop_count} finished ==========")

    terminate_reinit_children(children)
    log_info("========== REINIT mode completed ==========")
    return (ROUND_SUCCESS if failed_rounds == 0 else ROUND_FAILED, success_rounds, failed_rounds)


def main(argv: List[str]) -> int:
    if len(argv) not in (6, 7):
        print_usage(argv[0])
        return 1

    process_count = parse_uint32(argv[1], allow_zero=False)
    if process_count is None:
        log_error(f"Invalid processCount: {argv[1]} (must be a positive integer)")
        print_usage(argv[0])
        return 1

    device_id_start = parse_uint32(argv[2], allow_zero=True)
    if device_id_start is None:
        log_error(f"Invalid deviceIdStart: {argv[2]} (must be a non-negative integer)")
        print_usage(argv[0])
        return 1

    loop_count = parse_uint32(argv[3], allow_zero=False)
    if loop_count is None:
        log_error(f"Invalid loopCount: {argv[3]} (must be a positive integer)")
        print_usage(argv[0])
        return 1

    sleep_sec = parse_uint32(argv[4], allow_zero=True)
    if sleep_sec is None:
        log_error(f"Invalid sleepSec: {argv[4]} (must be a non-negative integer)")
        print_usage(argv[0])
        return 1

    restart_mode = parse_restart_mode(argv[5])
    if restart_mode is None:
        log_error(f"Invalid restartMode: {argv[5]} (must be 'full' or 'reinit')")
        print_usage(argv[0])
        return 1

    trace_point_config_path = argv[6] if len(argv) == 7 else None
    trace_path_display = "<empty>" if trace_point_config_path is None else trace_point_config_path
    log_info(
        f"Configuration: processCount={process_count}, deviceIdStart={device_id_start}, loopCount={loop_count}, "
        f"sleepSec={sleep_sec}, restartMode={restart_mode}, tracePointConfigPath={trace_path_display}"
    )

    if not register_parent_signal_handlers():
        log_error("Failed to register parent signal handlers")
        return 1

    if not validate_local_config():
        return 1

    trace_init_ok, trace_error = initialize_trace_point_config(trace_point_config_path)
    if not trace_init_ok:
        log_error(trace_error)
        return 1
    if TRACE_POINT_CONFIG_ENABLED:
        log_info(f"Loaded shared trace point config from {TRACE_POINT_CONFIG_SOURCE_PATH}")

    ctx = multiprocessing.get_context("spawn")
    success_rounds = 0
    failed_rounds = 0
    interrupted = False

    if restart_mode == RESTART_MODE_FULL:
        for round_index in range(loop_count):
            round_result = run_round(round_index, loop_count, process_count, device_id_start, sleep_sec, ctx)
            if round_result == ROUND_SUCCESS:
                success_rounds += 1
            elif round_result == ROUND_FAILED:
                failed_rounds += 1
            else:
                interrupted = True
                break

            if parent_exit_requested():
                interrupted = True
                break
    else:
        overall_result, success_rounds, failed_rounds = run_reinit_mode(
            loop_count, process_count, device_id_start, sleep_sec, ctx
        )
        if overall_result == ROUND_INTERRUPTED:
            interrupted = True

    interrupted = interrupted or parent_exit_requested()
    log_info("==========================================")
    log_info(
        f"Summary: {success_rounds} success / {failed_rounds} failed / "
        f"{'interrupted' if interrupted else 'not interrupted'} out of {loop_count} rounds"
    )

    print_stats(restart_mode)

    if parent_exit_requested():
        signal_number = PARENT_EXIT_SIGNAL
        log_error(f"Parent received termination signal {signal_number}, children were terminated before exit")
        re_raise_parent_exit_signal()
        return 128 + signal_number

    if failed_rounds > 0:
        log_error("Exit code: 1 (some rounds failed)")
        return 1

    log_info("Exit code: 0 (all rounds passed)")
    return 0


if __name__ == "__main__":
    multiprocessing.freeze_support()
    sys.exit(main(sys.argv))
