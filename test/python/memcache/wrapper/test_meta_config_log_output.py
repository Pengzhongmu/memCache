#!/usr/bin/env python
# coding=utf-8
# Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
# MemCache_Hybrid is licensed under Mulan PSL v2.
#
# Smoke test for MetaConfig.log_output_target Python binding.
# No NPU / mock server needed — only exercises the pybind11 property
# (string<->int round-trip via MetaLogOutputTarget* helpers).
#
# Run: python3 test/python/memcache/wrapper/test_meta_config_log_output.py
#      (requires: pip install output/memcache/wheel/memcache_hybrid-*.whl)

import sys
from memcache_hybrid import MetaConfig

FAILURE = 0


def check(cond, msg):
    global FAILURE
    if not cond:
        print(f"[FAIL] {msg}")
        FAILURE += 1
    else:
        print(f"[OK]   {msg}")


def main():
    # 1. default must be "file" (create_default_meta_config sets LOG_OUTPUT_TARGET_FILE)
    check(MetaConfig().log_output_target == "file", "default == 'file'")

    # 2. round-trip for all legal values
    for v in ("screen", "file", "both"):
        c = MetaConfig()
        c.log_output_target = v
        check(c.log_output_target == v, f"roundtrip {v!r} -> read back {c.log_output_target!r}")

    # 3. case-insensitive (BOTH / Screen / fIlE)
    cases = {"BOTH": "both", "Screen": "screen", "fIlE": "file"}
    for raw, want in cases.items():
        c = MetaConfig()
        c.log_output_target = raw
        check(c.log_output_target == want, f"case-insensitive {raw!r} -> {c.log_output_target!r}")

    # 4. unknown value falls back to "file" (consistent with C++ loader else branch)
    c = MetaConfig()
    c.log_output_target = "nonsense"
    check(c.log_output_target == "file", "unknown value falls back to 'file'")

    # 5. int form NOT accepted (string API; "2" is not "both")
    c = MetaConfig()
    c.log_output_target = "2"
    check(c.log_output_target == "file", "'2' (string) is unknown -> 'file', not both")

    # 6. __str__ / __repr__ contains the field (meta_config_to_string prints it)
    c = MetaConfig()
    c.log_output_target = "both"
    s = str(c)
    check("log_output_target: 2" in s, "__str__ contains 'log_output_target: 2'")
    c2 = MetaConfig()
    check("log_output_target: 1" in str(c2), "default __str__ shows 'log_output_target: 1'")

    print(f"\n{'ALL PASSED' if FAILURE == 0 else f'{FAILURE} FAILED'}")
    sys.exit(FAILURE)


if __name__ == "__main__":
    main()
