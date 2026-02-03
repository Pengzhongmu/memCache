#!/usr/bin/env python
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

from multiprocessing import Process
import os

import torch
import torch_npu
from mutil_process import read_worker, write_worker

if __name__ == "__main__":
    do_read = int(sys.argv[1]) != 0
    process_count = int(sys.argv[2])
    batch_size = int(sys.argv[3])
    block_size = int(sys.argv[4])
    call_count = int(sys.argv[5])
    is_2d = int(sys.argv[6]) == 0
    use_mooncake = int(sys.argv[7]) != 0
    is_hbm = int(sys.argv[8]) != 0

    print(f"主进程 PID: {os.getpid()}, {do_read=}, {process_count=}, {batch_size=}, {block_size=}, {call_count=}, {is_2d=}, {use_mooncake=}, {is_hbm=}")

    process = []
    # 创建两个子进程
    for index in range(process_count):
        if do_read:
            p = Process(target=read_worker, args=(index, batch_size, block_size, call_count, is_2d, is_hbm, use_mooncake, ))
            p.start()
            process.append(p)
        else:
            p = Process(target=write_worker, args=(index, batch_size, block_size, call_count, is_2d, is_hbm, use_mooncake, ))
            p.start()
            process.append(p)

    for i in range(process_count):
        process[i].join()
    print("所有子进程结束。")
