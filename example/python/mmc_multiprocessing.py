#!/usr/bin/env python3
import sys
import time
import multiprocessing as mp


def worker():
    """子进程执行的函数"""
    pid = mp.current_process().pid
    print(f"Worker process started, PID: {pid}")
    time.sleep(10)
    print(f"Worker process with PID {pid} exiting")


def main():
    if len(sys.argv) != 2:
        print("Usage: python3 test_mmc.py <number_of_processes>")
        sys.exit(1)

    try:
        n = int(sys.argv[1])
        if n <= 0:
            raise ValueError("Number of processes must be positive")
    except ValueError as e:
        print(f"Error: {e}")
        sys.exit(1)

    print(f"Starting {n} worker processes...")

    # 创建并启动子进程
    processes = []
    for i in range(n):
        p = mp.Process(target=worker)
        p.start()
        processes.append(p)

    # 等待所有子进程结束
    for p in processes:
        p.join()

    print("All processes completed.")


if __name__ == "__main__":
    main()
