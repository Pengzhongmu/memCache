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

import multiprocessing
import threading
import time
import traceback
import unittest
import uuid

import acl
import torch
import torch_npu

from memcache_hybrid import DistributedObjectStore
from memcache_hybrid import MetaService
from memcache_hybrid import QUERY_FLAG_GVA_READ_START


def start_meta_service():
    try:
        MetaService.main()
    except Exception as exc:
        print(f"MetaService failed: {exc}")


class TestExample(unittest.TestCase):
    SINGLE_CLIENT_DEVICE_ID = 3
    WRITER_DEVICE_ID = 3
    READER_DEVICE_ID = 4
    META_BOOTSTRAP_SECONDS = 3
    BARRIER_TIMEOUT_SECONDS = 30
    DEFAULT_SHAPE = (61, 10, 1024)

    @classmethod
    def setUpClass(cls):
        cls._meta_process = multiprocessing.Process(target=start_meta_service)
        cls._meta_process.start()
        print(f"MetaService started, pid={cls._meta_process.pid}")
        time.sleep(cls.META_BOOTSTRAP_SECONDS)

    @classmethod
    def tearDownClass(cls):
        proc = getattr(cls, "_meta_process", None)
        if proc is None:
            return

        print(f"Stopping MetaService, pid={proc.pid}")
        if proc.is_alive():
            proc.terminate()
            proc.join(timeout=2)
            if proc.is_alive():
                proc.kill()
                proc.join()

    def _set_device(self, device_id):
        acl.init()
        ret = acl.rt.set_device(device_id)
        self.assertEqual(ret, 0)

    def _sync_stream(self):
        torch_npu.npu.current_stream().synchronize()

    def _init_store(self, device_id):
        self._set_device(device_id)
        store = DistributedObjectStore()
        res = store.init(device_id)
        self.assertEqual(res, 0)
        return store

    def _build_write_tensors(self, num_tensors=4, shape=None):
        shape = shape or self.DEFAULT_SHAPE
        write_tensors = []
        buffers = []
        sizes = []
        for _ in range(num_tensors):
            tensor = torch.randint(
                low=0,
                high=256,
                size=shape,
                dtype=torch.uint8,
                device=torch.device("npu"),
            )
            write_tensors.append(tensor)
            buffers.append(tensor.data_ptr())
            sizes.append(tensor.element_size() * tensor.nelement())
        self._sync_stream()
        return write_tensors, buffers, sizes

    def _build_read_tensors(self, num_tensors=4, shape=None):
        shape = shape or self.DEFAULT_SHAPE
        read_tensors = []
        buffers = []
        for _ in range(num_tensors):
            tensor = torch.empty(
                size=shape,
                dtype=torch.uint8,
                device=torch.device("npu"),
            )
            read_tensors.append(tensor)
            buffers.append(tensor.data_ptr())
        return read_tensors, buffers

    def _build_keys(self, prefix, num_keys=4):
        suffix = uuid.uuid4().hex[:8]
        return [f"{prefix}_{suffix}_{idx}" for idx in range(num_keys)]

    def _wait_barrier(self, barrier, stage_name):
        try:
            barrier.wait(timeout=self.BARRIER_TIMEOUT_SECONDS)
        except threading.BrokenBarrierError as exc:
            raise RuntimeError(f"barrier broken while waiting for stage={stage_name}") from exc

    def test_1_single_client(self):
        print("------------------------------ start single client ------------------------------")
        store = self._init_store(self.SINGLE_CLIENT_DEVICE_ID)
        try:
            keys = self._build_keys("single_client_key")
            write_tensors, buffers, sizes = self._build_write_tensors(num_tensors=len(keys))
            read_tensors, read_buffers = self._build_read_tensors(num_tensors=len(keys))
            read2_tensors, read2_buffers = self._build_read_tensors(num_tensors=len(keys))

            gvas = store.batch_alloc(keys, sizes)
            self.assertEqual(len(gvas), len(keys))

            ret = store.batch_copy(gvas, buffers, sizes, 0)
            self.assertEqual(ret, 0)

            infos = store.batch_get_key_info(keys, QUERY_FLAG_GVA_READ_START)
            self.assertEqual(len(infos), len(keys))

            ret = store.batch_copy(gvas, read_buffers, sizes, 1)
            self.assertEqual(ret, 0)
            self._sync_stream()

            for read_tensor, write_tensor in zip(read_tensors, write_tensors):
                self.assertEqual(read_tensor.sum().item(), write_tensor.sum().item())

            ret = store.batch_get_into(keys, read2_buffers, sizes, 1)
            self.assertEqual(ret, [0] * len(keys))
            self._sync_stream()

            for read_tensor, write_tensor in zip(read2_tensors, write_tensors):
                self.assertEqual(read_tensor.sum().item(), write_tensor.sum().item())
        finally:
            store.close()

        print("------------------------------ over single client -------------------------------")

    def test_2_two_clients_with_barrier(self):
        print("------------------------------ start two clients ------------------------------")
        keys = self._build_keys("two_client_key")
        barrier = threading.Barrier(2)
        shared = {}
        errors = []

        def run_client(name, client_func):
            try:
                client_func()
            except Exception:
                errors.append(f"[{name}]\n{traceback.format_exc()}")
                try:
                    barrier.abort()
                except threading.BrokenBarrierError:
                    pass

        def client_writer():
            store = self._init_store(self.WRITER_DEVICE_ID)
            try:
                self._wait_barrier(barrier, "clients_ready")

                write_tensors, write_buffers, sizes = self._build_write_tensors(num_tensors=len(keys))
                gvas = store.batch_alloc(keys, sizes)
                if len(gvas) != len(keys):
                    raise AssertionError(f"batch_alloc returned {len(gvas)} gvas, expect {len(keys)}")

                ret = store.batch_copy(gvas, write_buffers, sizes, 0)
                if ret != 0:
                    raise AssertionError(f"writer batch_copy failed, ret={ret}")
                self._sync_stream()

                shared["gvas"] = gvas
                shared["sizes"] = sizes
                shared["write_sums"] = [tensor.sum().item() for tensor in write_tensors]

                self._wait_barrier(barrier, "writer_finished")
                self._wait_barrier(barrier, "reader_verified")
            finally:
                store.close()

        def client_reader():
            store = self._init_store(self.READER_DEVICE_ID)
            try:
                self._wait_barrier(barrier, "clients_ready")
                self._wait_barrier(barrier, "writer_finished")

                read_tensors, read_buffers = self._build_read_tensors(num_tensors=len(keys))
                infos = store.batch_get_key_info(keys, QUERY_FLAG_GVA_READ_START)
                if len(infos) != len(keys):
                    raise AssertionError(f"batch_get_key_info returned {len(infos)} infos, expect {len(keys)}")

                queried_gvas = []
                for info in infos:
                    gva_list = info.gva_list()
                    if len(gva_list) != 1:
                        raise AssertionError(f"expect a single gva for each key, got {gva_list}")
                    queried_gvas.append(gva_list[0])

                if queried_gvas != shared["gvas"]:
                    raise AssertionError(f"queried_gvas={queried_gvas} mismatch writer_gvas={shared['gvas']}")

                ret = store.batch_copy(queried_gvas, read_buffers, shared["sizes"], 1)
                if ret != 0:
                    raise AssertionError(f"reader batch_copy failed, ret={ret}")
                self._sync_stream()

                read_sums = [tensor.sum().item() for tensor in read_tensors]
                if read_sums != shared["write_sums"]:
                    raise AssertionError(f"read_sums={read_sums} mismatch write_sums={shared['write_sums']}")

                shared["read_sums"] = read_sums
                self._wait_barrier(barrier, "reader_verified")
            finally:
                store.close()

        threads = [
            threading.Thread(target=lambda: run_client("writer", client_writer), name="writer-client"),
            threading.Thread(target=lambda: run_client("reader", client_reader), name="reader-client"),
        ]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join(timeout=60)

        for thread in threads:
            self.assertFalse(thread.is_alive(), f"{thread.name} did not finish in time")

        if errors:
            self.fail("\n".join(errors))

        self.assertEqual(shared["read_sums"], shared["write_sums"])
        print("------------------------------ over two clients -------------------------------")


if __name__ == "__main__":
    unittest.main()
