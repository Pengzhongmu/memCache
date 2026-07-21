#!/usr/bin/env python
# coding=utf-8
# Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
# MemCache_Hybrid is licensed under Mulan PSL v2.
#
# Runtime + precedence test for log_output_target.
# Starts a real MetaService per mode via Python MetaConfig, then verifies
# stdout/file output actually matches the target. Also verifies that
# MetaService.setup(config) fully overrides the config file.
#
# Prerequisites:
#   - pip install output/memcache/wheel/memcache_hybrid-*.whl
#   - memfabric_hybrid + acl available (MetaService.main() needs them)
#   - ports 15000/16000/18000 free (5000 may be taken in dev env)
#
# Run: python3 test/python/memcache/wrapper/test_meta_log_output_runtime.py

import os
import re
import shutil
import signal
import subprocess
import sys
import time

LOG_DIR = "/tmp/memcache_logs"
# Match our spdlogger format only: <ts> <tid digits> <lowercase level> space
# Excludes MmcOutLogger bootstrap line (<ts> INFO [PID-TID][ which is stdout
# before SPDLOG_Init and is NOT controlled by log_output_target).
SPDLOG_RE = re.compile(r"^\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d+ \d+ (trace|debug|info|warn|error|critical) ")

STARTER_SCRIPT = """
import sys
from memcache_hybrid import MetaConfig, MetaService
mode = sys.argv[1]
config = MetaConfig()
config.meta_service_url = "tcp://127.0.0.1:15000"
config.config_store_url = "tcp://127.0.0.1:16000"
config.metrics_url = "http://127.0.0.1:18000"
config.log_path = "/tmp/memcache_logs"
config.log_output_target = mode
assert MetaService.setup(config) == 0
MetaService.main()
"""

FAILURE = 0


def check(cond, msg):
    global FAILURE
    if not cond:
        print(f"[FAIL] {msg}")
        FAILURE += 1
    else:
        print(f"[OK]   {msg}")


def start_meta(mode, env_extra=None):
    """Start meta service in subprocess, return (stdout, log_file_path)."""
    shutil.rmtree(LOG_DIR, ignore_errors=True)
    os.makedirs(LOG_DIR + "/logs", exist_ok=True)
    starter_path = "/tmp/_meta_starter_mode.py"
    with open(starter_path, "w") as f:
        f.write(STARTER_SCRIPT)
    env = dict(os.environ)
    if env_extra:
        env.update(env_extra)
    proc = subprocess.Popen(
        ["python3", starter_path, mode], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env
    )
    time.sleep(3.5)
    proc.send_signal(signal.SIGTERM)
    try:
        out, _ = proc.communicate(timeout=6)
    except subprocess.TimeoutExpired:
        proc.kill()
        out, _ = proc.communicate()
    return out, os.path.join(LOG_DIR, "logs", "mmc-meta.log")


def spdlog_lines(text):
    return [l for l in text.splitlines() if SPDLOG_RE.match(l)]


def test_mode(mode, expect_stdout, expect_file):
    out, log_file = start_meta(mode)
    stdout_lines = spdlog_lines(out)
    files_exist = os.path.exists(log_file)
    file_lines = spdlog_lines(open(log_file).read()) if files_exist else []
    stdout_has = len(stdout_lines) > 0
    check(stdout_has == expect_stdout, f"{mode}: stdout has spdlog lines = {stdout_has} (expected {expect_stdout})")
    check(files_exist == expect_file, f"{mode}: log file exists = {files_exist} (expected {expect_file})")
    if expect_file:
        check(len(file_lines) > 0, f"{mode}: log file has spdlog lines = {len(file_lines) > 0}")


def test_setup_overrides_config_file():
    """setup(config) with screen must win over config file's both."""
    conf = "/tmp/_mmc-meta-both.conf"
    with open(conf, "w") as f:
        f.write(
            "ock.mmc.log_output_target = both\n"
            "ock.mmc.meta_service_url = tcp://127.0.0.1:15000\n"
            "ock.mmc.meta_service.config_store_url = tcp://127.0.0.1:16000\n"
            "ock.mmc.meta_service.metrics_url = http://127.0.0.1:18000\n"
            "ock.mmc.log_path = /tmp/memcache_logs\n"
        )
    # starter that sets screen programmatically + points env to the both-file
    starter = """
import os
os.environ["MMC_META_CONFIG_PATH"] = "/tmp/_mmc-meta-both.conf"
from memcache_hybrid import MetaConfig, MetaService
config = MetaConfig()
config.meta_service_url = "tcp://127.0.0.1:15000"
config.config_store_url = "tcp://127.0.0.1:16000"
config.metrics_url = "http://127.0.0.1:18000"
config.log_path = "/tmp/memcache_logs"
config.log_output_target = "screen"   # opposite of file's "both"
assert MetaService.setup(config) == 0
MetaService.main()
"""
    shutil.rmtree(LOG_DIR, ignore_errors=True)
    os.makedirs(LOG_DIR + "/logs", exist_ok=True)
    sp = "/tmp/_meta_starter_prec.py"
    with open(sp, "w") as f:
        f.write(starter)
    proc = subprocess.Popen(["python3", sp], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    time.sleep(3.5)
    proc.send_signal(signal.SIGTERM)
    try:
        out, _ = proc.communicate(timeout=6)
    except subprocess.TimeoutExpired:
        proc.kill()
        out, _ = proc.communicate()
    # setup(screen) wins -> no files; if config file(both) had won -> files exist
    files_exist = os.path.exists(os.path.join(LOG_DIR, "logs", "mmc-meta.log"))
    check(not files_exist, "setup(screen) overrides config file(both): no file created")
    banner = next((l for l in out.splitlines() if "log output target" in l), "")
    check("log output target: 0" in banner, f"banner shows target=0 (screen wins): {banner.strip()}")


def main():
    print("=== mode screen (target=0) ===")
    test_mode("screen", expect_stdout=True, expect_file=False)
    print("\n=== mode file (target=1) ===")
    test_mode("file", expect_stdout=False, expect_file=True)
    print("\n=== mode both (target=2) ===")
    test_mode("both", expect_stdout=True, expect_file=True)
    print("\n=== precedence: setup() vs config file ===")
    test_setup_overrides_config_file()
    print(f"\n{'ALL PASSED' if FAILURE == 0 else f'{FAILURE} FAILED'}")
    sys.exit(FAILURE)


if __name__ == "__main__":
    main()
