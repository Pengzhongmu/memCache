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

"""hostShmExample for testing DistributedObjectStore."""

import argparse
import multiprocessing
import os
import pickle
import queue
import signal
import sys
import time
import traceback
from dataclasses import dataclass
from typing import Dict, Iterable, Set, Tuple

from memcache_hybrid import DistributedObjectStore


DEFAULT_DEVICE_IDS: Tuple[int, int] = (0, 1)
DEFAULT_RESULT_TIMEOUT_SECONDS = 30000000.0
FORCE_KILL_TIMEOUT_SECONDS = 1.0
PROCESS_POLL_INTERVAL_SECONDS = 0.5
VALUE_SIZE_BYTES = 8192  # 8KB
KEYS_PER_PROCESS = 10000000
BATCH_SIZE = 100


@dataclass
class ProcessInfo:
    process: multiprocessing.Process
    device_id: int
    pid: int
    status: str


def log_info(message: str) -> None:
    print(f"[INFO] {message}", flush=True)


def log_error(message: str) -> None:
    print(f"[ERROR] {message}", file=sys.stderr, flush=True)


def signal_handler(signum, frame):
    del frame
    log_info(f"Received signal {signum}, cleaning up")
    sys.exit(0)


def report_result(result_queue, device_id: int, status: str, message: str) -> None:
    if result_queue is not None:
        result_queue.put((device_id, status, message))


def child_worker(device_id: int, shared_stop_flag, result_queue=None):
    signal.signal(signal.SIGTERM, signal_handler)
    signal.signal(signal.SIGINT, signal.SIG_IGN)

    try:
        log_info(f"Child[{device_id}] PID={os.getpid()} initializing")

        store = DistributedObjectStore()
        log_info(f"Child[{device_id}] DistributedObjectStore created")

        init_result = store.init(device_id)
        if init_result != 0:
            message = f"Child[{device_id}] Failed to initialize, error code={init_result}"
            log_error(message)
            report_result(result_queue, device_id, "error", message)
            return

        log_info(f"Child[{device_id}] DistributedObjectStore initialized")

        test_value = os.urandom(VALUE_SIZE_BYTES)

        log_info(
            f"Child[{device_id}] PUT {KEYS_PER_PROCESS} keys, value_size={VALUE_SIZE_BYTES} bytes, batch_size={BATCH_SIZE}")
        put_start = time.time()
        for batch_start in range(0, KEYS_PER_PROCESS, BATCH_SIZE):
            batch_end = min(batch_start + BATCH_SIZE, KEYS_PER_PROCESS)

            for i in range(batch_start, batch_end):
                test_key = f"test_key_{device_id}_{i}"
                store.put(test_key, test_value)

            for i in range(batch_start, batch_end):
                test_key = f"test_key_{device_id}_{i}"
                retrieved = store.get(test_key)
                if retrieved != test_value:
                    message = f"Child[{device_id}] Data mismatch for key={test_key} in batch [{batch_start},{batch_end})!"
                    log_error(message)
                    report_result(result_queue, device_id, "error", message)
                    return

            log_info(f"Child[{device_id}] Batch [{batch_start},{batch_end}) PUT+GET verified")

        put_elapsed = time.time() - put_start
        log_info(
            f"Child[{device_id}] All PUT+GET done, elapsed={put_elapsed:.2f}s, "
            f"throughput={KEYS_PER_PROCESS / put_elapsed:.0f} ops/s"
        )

        log_info(f"Child[{device_id}] GET verification passed for all keys")

        success_message = f"Child[{device_id}] Validation SUCCESS"
        log_info(success_message)
        report_result(result_queue, device_id, "success", success_message)

        while not shared_stop_flag.value:
            time.sleep(PROCESS_POLL_INTERVAL_SECONDS)

        log_info(f"Child[{device_id}] Shutting down")

    except Exception as exc:
        message = f"Child[{device_id}] Exception: {exc}"
        log_error(message)
        traceback.print_exc()
        report_result(result_queue, device_id, "error", message)


class HostShmExampleManager:
    MAX_PROCESSES = 128

    def __init__(self):
        self.processes: Dict[int, ProcessInfo] = {}
        self.stop_flags: Dict[int, multiprocessing.Value] = {}
        self._cleaning_up = False

    def start_process(self, device_id: int, result_queue=None) -> bool:
        if device_id < 0 or device_id >= self.MAX_PROCESSES:
            log_error(f"Process ID out of range. Valid range: 0-{self.MAX_PROCESSES - 1}")
            return False

        if device_id in self.processes and self.processes[device_id].process.is_alive():
            log_error(f"Process {device_id} is already running")
            return False

        stop_flag = multiprocessing.Value("i", 0)
        proc = multiprocessing.Process(target=child_worker, args=(device_id, stop_flag, result_queue))
        proc.start()

        self.processes[device_id] = ProcessInfo(
            process=proc,
            device_id=device_id,
            pid=proc.pid,
            status="running",
        )
        self.stop_flags[device_id] = stop_flag

        log_info(f"Started process {device_id} with PID={proc.pid}")
        return True

    def kill_range(self, start: int, end: int):
        log_info(f"Killing processes {start} to {end}")
        for device_id in range(start, end + 1):
            if device_id not in self.processes:
                continue
            proc_info = self.processes[device_id]
            if proc_info.process.is_alive():
                log_info(f"Killing process {device_id} (PID={proc_info.pid})")
                proc_info.process.terminate()
                proc_info.process.join(timeout=2)
                if proc_info.process.is_alive():
                    proc_info.process.kill()
                    proc_info.process.join()
                proc_info.status = "killed"
            else:
                log_info(f"Process {device_id} already dead")

    def restart_range(self, start: int, end: int):
        log_info(f"Restarting processes {start} to {end}")
        self.kill_range(start, end)
        time.sleep(PROCESS_POLL_INTERVAL_SECONDS)
        for device_id in range(start, end + 1):
            self.start_process(device_id)

    def list_processes(self):
        if not self.processes:
            print("\nNo processes started yet.\n")
            return

        print("\n" + "=" * 60)
        print(f"{'ID':<5} {'PID':<10} {'Status':<15}")
        print("=" * 60)
        for device_id in sorted(self.processes.keys()):
            proc_info = self.processes[device_id]
            status = "running" if proc_info.process.is_alive() else "dead"
            print(f"{device_id:<5} {proc_info.pid:<10} {status:<15}")
        print("=" * 60 + "\n")

    def cleanup(self):
        if self._cleaning_up:
            return
        self._cleaning_up = True

        log_info("Cleaning up all processes")

        for stop_flag in self.stop_flags.values():
            stop_flag.value = 1

        for proc_info in self.processes.values():
            if proc_info.process.is_alive():
                try:
                    os.kill(proc_info.pid, signal.SIGTERM)
                except ProcessLookupError:
                    pass

        deadline = time.time() + FORCE_KILL_TIMEOUT_SECONDS
        for proc_info in self.processes.values():
            remaining = max(0.0, deadline - time.time())
            if proc_info.process.is_alive():
                proc_info.process.join(timeout=remaining)

        for device_id, proc_info in self.processes.items():
            if proc_info.process.is_alive():
                log_info(f"Force killing process {device_id} (PID={proc_info.pid})")
                try:
                    os.kill(proc_info.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
                proc_info.process.join(timeout=FORCE_KILL_TIMEOUT_SECONDS)

        log_info("All processes cleaned up")

    def wait_for_validation(self, device_ids: Iterable[int], result_queue) -> int:
        pending: Set[int] = set(device_ids)
        deadline = time.time() + DEFAULT_RESULT_TIMEOUT_SECONDS

        while pending:
            remaining = max(0.0, deadline - time.time())
            if remaining == 0.0:
                log_error(f"Timed out waiting for validation from processes: {sorted(pending)}")
                return 1

            try:
                device_id, status, message = result_queue.get(
                    timeout=min(PROCESS_POLL_INTERVAL_SECONDS, remaining)
                )
            except queue.Empty:
                device_id = None
                status = None
                message = None

            if device_id is not None and device_id in pending:
                if status == "success":
                    pending.remove(device_id)
                    log_info(f"Process {device_id} completed validation")
                else:
                    log_error(message or f"Process {device_id} failed")
                    return 1

            for pending_device_id in list(pending):
                proc_info = self.processes.get(pending_device_id)
                if proc_info is not None and not proc_info.process.is_alive():
                    log_error(f"Process {pending_device_id} exited before reporting success")
                    return 1

        log_info("All requested processes completed validation")
        return 0

    def run_non_interactive(self) -> int:
        device_ids = DEFAULT_DEVICE_IDS
        result_queue = multiprocessing.Queue()

        try:
            for device_id in device_ids:
                if not self.start_process(device_id, result_queue=result_queue):
                    return 1

            return self.wait_for_validation(device_ids, result_queue)
        finally:
            self.cleanup()
            result_queue.close()
            result_queue.join_thread()

    def run_interactive(self):
        print("\nhostShmExample interactive manager (Max ID: 0-127)")
        print("Commands:")
        print("  list                  - List all running processes")
        print("  start <id>            - Start a single process by ID")
        print("  start <start> <end>   - Start processes in range [start, end]")
        print("  kill <start> <end>    - Kill processes in range [start, end]")
        print("  restart <start> <end> - Restart processes in range [start, end]")
        print("  quit                  - Exit and cleanup")
        print()

        while True:
            try:
                cmd = input(">>> ").strip()
                if not cmd:
                    continue

                parts = cmd.split()
                command = parts[0].lower()

                if command == "list":
                    self.list_processes()

                elif command == "start":
                    if len(parts) == 2:
                        try:
                            device_id = int(parts[1])
                            self.start_process(device_id)
                        except ValueError:
                            print("Invalid ID")
                    elif len(parts) == 3:
                        try:
                            start = int(parts[1])
                            end = int(parts[2])
                            for device_id in range(start, end + 1):
                                self.start_process(device_id)
                        except ValueError:
                            print("Invalid range values")
                    else:
                        print("Usage: start <id> or start <start> <end>")

                elif command == "kill":
                    if len(parts) != 3:
                        print("Usage: kill <start> <end>")
                        continue
                    try:
                        start = int(parts[1])
                        end = int(parts[2])
                        self.kill_range(start, end)
                    except ValueError:
                        print("Invalid range values")

                elif command == "restart":
                    if len(parts) != 3:
                        print("Usage: restart <start> <end>")
                        continue
                    try:
                        start = int(parts[1])
                        end = int(parts[2])
                        self.restart_range(start, end)
                    except ValueError:
                        print("Invalid range values")

                elif command == "quit":
                    break

                else:
                    print(f"Unknown command: {command}")

            except KeyboardInterrupt:
                print("\nReceived Ctrl+C, exiting...")
                break
            except EOFError:
                print("\nReceived EOF, exiting...")
                break

        self.cleanup()


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Run hostShmExample in non-interactive or interactive mode."
    )
    parser.add_argument(
        "--interactive",
        action="store_true",
        help="Run the original interactive process manager.",
    )
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    manager = HostShmExampleManager()

    def parent_sigint_handler(signum, frame):
        del signum, frame
        if manager._cleaning_up:
            log_info("Force exit on second Ctrl+C")
            os._exit(1)
        log_info("Received Ctrl+C, cleaning up all processes")
        manager.cleanup()
        sys.exit(0)

    signal.signal(signal.SIGINT, parent_sigint_handler)

    if args.interactive:
        log_info("Starting hostShmExample in interactive mode (process ID range: 0-127)")
        log_info("Use 'start' command to launch processes")
        manager.run_interactive()
        log_info("Exiting")
        return 0

    log_info(
        "Starting hostShmExample in non-interactive mode with process IDs 0 and 1"
    )
    exit_code = manager.run_non_interactive()
    if exit_code == 0:
        log_info("hostShmExample completed successfully")
    else:
        log_error("hostShmExample failed")
    return exit_code


if __name__ == "__main__":
    sys.exit(main())
