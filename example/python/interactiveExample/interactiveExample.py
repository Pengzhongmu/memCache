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

"""Interactive process management example for testing DistributedObjectStore."""

import multiprocessing
import os
import pickle
import signal
import sys
import time
from dataclasses import dataclass
from typing import Dict, Optional

from memcache_hybrid import DistributedObjectStore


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
    log_info(f"Received signal {signum}, cleaning up")
    sys.exit(0)


def child_worker(device_id: int, shared_stop_flag):
    signal.signal(signal.SIGTERM, signal_handler)
    signal.signal(signal.SIGINT, signal.SIG_IGN)

    try:
        log_info(f"Child[{device_id}] PID={os.getpid()} initializing")
        
        store = DistributedObjectStore()
        log_info(f"Child[{device_id}] DistributedObjectStore created")

        init_result = store.init(device_id)
        if init_result != 0:
            log_error(f"Child[{device_id}] Failed to initialize, error code={init_result}")
            return
        
        log_info(f"Child[{device_id}] DistributedObjectStore initialized")

        test_key = f"test_key_{device_id}"
        test_value = {"device_id": device_id, "pid": os.getpid(), "timestamp": time.time()}
        test_data = pickle.dumps(test_value)
        
        store.put(test_key, test_data)
        log_info(f"Child[{device_id}] PUT key={test_key} value={test_value}")

        retrieved = store.get(test_key)
        retrieved_value = pickle.loads(retrieved)
        log_info(f"Child[{device_id}] GET key={test_key} value={retrieved_value}")

        if retrieved_value != test_value:
            log_error(f"Child[{device_id}] Data mismatch! Expected {test_value}, got {retrieved_value}")
            return

        log_info(f"Child[{device_id}] Validation SUCCESS")
        
        while not shared_stop_flag.value:
            time.sleep(0.5)
        
        log_info(f"Child[{device_id}] Shutting down")
        
    except Exception as exc:
        log_error(f"Child[{device_id}] Exception: {exc}")
        import traceback
        traceback.print_exc()


class InteractiveManager:
    MAX_PROCESSES = 128

    def __init__(self):
        self.processes: Dict[int, ProcessInfo] = {}
        self.stop_flags: Dict[int, multiprocessing.Value] = {}
        self._cleaning_up = False

    def start_process(self, device_id: int) -> bool:
        if device_id < 0 or device_id >= self.MAX_PROCESSES:
            log_error(f"Process ID out of range. Valid range: 0-{self.MAX_PROCESSES - 1}")
            return False

        if device_id in self.processes and self.processes[device_id].process.is_alive():
            log_error(f"Process {device_id} is already running")
            return False

        stop_flag = multiprocessing.Value('i', 0)
        proc = multiprocessing.Process(target=child_worker, args=(device_id, stop_flag))
        proc.start()
        
        self.processes[device_id] = ProcessInfo(
            process=proc,
            device_id=device_id,
            pid=proc.pid,
            status="running"
        )
        self.stop_flags[device_id] = stop_flag
        
        log_info(f"Started process {device_id} with PID={proc.pid}")
        return True

    def kill_range(self, start: int, end: int):
        log_info(f"Killing processes {start} to {end}")
        for i in range(start, end + 1):
            if i in self.processes:
                proc_info = self.processes[i]
                if proc_info.process.is_alive():
                    log_info(f"Killing process {i} (PID={proc_info.pid})")
                    proc_info.process.terminate()
                    proc_info.process.join(timeout=2)
                    if proc_info.process.is_alive():
                        proc_info.process.kill()
                        proc_info.process.join()
                    proc_info.status = "killed"
                else:
                    log_info(f"Process {i} already dead")

    def restart_range(self, start: int, end: int):
        log_info(f"Restarting processes {start} to {end}")
        self.kill_range(start, end)
        time.sleep(0.5)
        for i in range(start, end + 1):
            self.start_process(i)

    def list_processes(self):
        if not self.processes:
            print("\nNo processes started yet.\n")
            return

        print("\n" + "=" * 60)
        print(f"{'ID':<5} {'PID':<10} {'Status':<15}")
        print("=" * 60)
        for device_id in sorted(self.processes.keys()):
            proc_info = self.processes[device_id]
            is_alive = proc_info.process.is_alive()
            status = "running" if is_alive else "dead"
            print(f"{device_id:<5} {proc_info.pid:<10} {status:<15}")
        print("=" * 60 + "\n")

    def cleanup(self):
        if self._cleaning_up:
            return
        self._cleaning_up = True

        log_info("Cleaning up all processes")

        # Signal all children to stop gracefully
        for device_id, stop_flag in self.stop_flags.items():
            stop_flag.value = 1

        # Send SIGTERM to all alive children immediately
        for device_id, proc_info in self.processes.items():
            if proc_info.process.is_alive():
                try:
                    os.kill(proc_info.pid, signal.SIGTERM)
                except ProcessLookupError:
                    pass

        # Wait briefly for graceful exit (1 second total budget)
        deadline = time.time() + 1.0
        for device_id, proc_info in self.processes.items():
            remaining = max(0, deadline - time.time())
            if proc_info.process.is_alive():
                proc_info.process.join(timeout=remaining)

        # Force kill any survivors with SIGKILL
        for device_id, proc_info in self.processes.items():
            if proc_info.process.is_alive():
                log_info(f"Force killing process {device_id} (PID={proc_info.pid})")
                try:
                    os.kill(proc_info.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
                proc_info.process.join(timeout=1)

        log_info("All processes cleaned up")

    def run_interactive(self):
        print("\nInteractive Process Manager (Max ID: 0-127)")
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
                            for i in range(start, end + 1):
                                self.start_process(i)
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


def main():
    log_info("Starting interactive manager (process ID range: 0-127)")
    log_info("Use 'start' command to launch processes")

    manager = InteractiveManager()

    def parent_sigint_handler(signum, frame):
        if manager._cleaning_up:
            # Second Ctrl+C: force exit immediately
            log_info("Force exit on second Ctrl+C")
            os._exit(1)
        log_info("Received Ctrl+C, cleaning up all processes")
        manager.cleanup()
        sys.exit(0)

    signal.signal(signal.SIGINT, parent_sigint_handler)

    manager.run_interactive()

    log_info("Exiting")


if __name__ == "__main__":
    main()
