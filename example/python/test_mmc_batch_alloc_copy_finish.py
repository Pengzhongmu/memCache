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

"""Test script for the batch_alloc / batch_copy / batch_copy_layers / batch_write_finish /
get_key_info / batch_get_key_info / batch_add_lease / batch_remove_lease interface group.

Flow summary:
  Write side: batch_alloc -> batch_copy (write) -> batch_write_finish
  Read  side: batch_get_key_info -> batch_add_lease -> batch_copy (read) -> batch_remove_lease
"""

import unittest

import torch
import torch_npu

from memcache_hybrid import (
    DistributedObjectStore,
    KeyInfo,
    L2G,
    G2L,
    G2H,
    H2G,
    AUTO,
)
import acl

acl.init()
device_count, _ = acl.rt.get_device_count()
print("device count:", device_count)
acl.rt.set_device(device_count - 1)

MEDIA_HBM = 0
MEDIA_DRAM = 1

NUM_LAYERS = 4
BLOCK_SIZE = 1024
BLOB_SIZE = NUM_LAYERS * BLOCK_SIZE


class TestBatchAllocCopyFinish(unittest.TestCase):
    """End-to-end test for the GVA-based batch write/read flow."""

    @classmethod
    def setUpClass(cls):
        cls.store = DistributedObjectStore()
        ret = cls.store.init(device_count - 1)
        assert ret == 0, f"store.init failed: {ret}"

    @classmethod
    def tearDownClass(cls):
        cls.store.close()
        print("object store destroyed")

    def _alloc_hbm_tensors(self, count, fill_value):
        tensors = []
        for i in range(count):
            t = torch.full(size=(BLOB_SIZE,), fill_value=fill_value, dtype=torch.uint8, device="npu")
            tensors.append(t)
        return tensors

    def test_batch_alloc_copy_write_finish_read(self):
        """batch_alloc -> batch_copy(write) -> batch_write_finish ->
        batch_get_key_info -> batch_add_lease -> batch_copy(read) -> verify -> batch_remove_lease."""
        keys = [f"ba-key-{i}" for i in range(3)]
        sizes = [BLOB_SIZE] * len(keys)

        # 1) batch_alloc: allocate HBM GVA blobs.
        gvas = self.store.batch_alloc(keys, sizes, media=MEDIA_HBM)
        self.assertEqual(len(gvas), len(keys))
        for gva in gvas:
            self.assertNotEqual(gva, 0, "batch_alloc returned zero GVA")

        # 2) Prepare source NPU tensors with distinct fill values.
        src_tensors = [self._alloc_hbm_tensors(1, i + 1)[0] for i in range(len(keys))]

        # 3) batch_copy write: local HBM -> global GVA (does NOT flip state).
        write_ret = self.store.batch_copy(
            gva_ptrs=gvas,
            buffer_ptrs=[t.data_ptr() for t in src_tensors],
            sizes=sizes,
            direct=L2G,
        )
        self.assertEqual(write_ret, 0, f"batch_copy write failed: {write_ret}")

        # 4) batch_write_finish: notify meta service that writes are done.
        finish_results = self.store.batch_write_finish(keys=keys, res=[0] * len(keys))
        self.assertEqual(finish_results, [0] * len(keys), f"batch_write_finish failed: {finish_results}")

        # 5) batch_get_key_info: verify blobs are now READABLE.
        key_infos = self.store.batch_get_key_info(keys)
        self.assertEqual(len(key_infos), len(keys))
        for info in key_infos:
            self.assertGreater(info.size(), 0, "KeyInfo.size should be > 0 after write finish")
            self.assertEqual(len(info.gva_list()), len(info.loc_list()))

        # 6) get_key_info: single-key query should match batch result.
        single_info = self.store.get_key_info(keys[0])
        self.assertEqual(single_info.size(), key_infos[0].size())

        # 7) batch_add_lease: acquire read lease before reading.
        lease_results = self.store.batch_add_lease(keys=keys)
        self.assertEqual(lease_results, [0] * len(keys), f"batch_add_lease failed: {lease_results}")

        # 8) batch_copy read: global GVA -> local HBM.
        dst_tensors = [torch.zeros(size=(BLOB_SIZE,), dtype=torch.uint8, device="npu") for _ in range(len(keys))]
        read_ret = self.store.batch_copy(
            gva_ptrs=gvas,
            buffer_ptrs=[t.data_ptr() for t in dst_tensors],
            sizes=sizes,
            direct=G2L,
        )
        self.assertEqual(read_ret, 0, f"batch_copy read failed: {read_ret}")

        # 9) Verify data integrity.
        for i in range(len(keys)):
            self.assertTrue(torch.equal(src_tensors[i], dst_tensors[i]), f"data mismatch at key {keys[i]}")

        # 10) batch_remove_lease: release read lease.
        remove_lease_ret = self.store.batch_remove_lease(keys=keys)
        self.assertEqual(remove_lease_ret, 0, f"batch_remove_lease failed: {remove_lease_ret}")

        # Cleanup.
        self.store.remove_batch(keys)

    def test_batch_copy_layers_write_finish_read(self):
        """batch_copy_layers variant: multi-layer write -> batch_write_finish -> read back."""
        keys = [f"layers-key-{i}" for i in range(2)]
        total_sizes = [BLOB_SIZE] * len(keys)
        layer_sizes = [[BLOCK_SIZE] * NUM_LAYERS for _ in range(len(keys))]

        # 1) batch_alloc.
        gvas = self.store.batch_alloc(keys, total_sizes, media=MEDIA_HBM)
        for gva in gvas:
            self.assertNotEqual(gva, 0)

        # 2) Prepare layered source tensors: [NUM_LAYERS][BLOCK_SIZE] per key.
        src_layers = []
        for k in range(len(keys)):
            layers = []
            for l in range(NUM_LAYERS):
                fill = (k + 1) * 10 + l
                t = torch.full(size=(BLOCK_SIZE,), fill_value=fill, dtype=torch.uint8, device="npu")
                layers.append(t)
            src_layers.append(layers)

        # 3) batch_copy_layers write.
        write_ret = self.store.batch_copy_layers(
            gva_ptrs=gvas,
            buffer_ptrs=[[layer.data_ptr() for layer in layers] for layers in src_layers],
            sizes=layer_sizes,
            direct=L2G,
        )
        self.assertEqual(write_ret, 0, f"batch_copy_layers write failed: {write_ret}")

        # 4) batch_write_finish.
        finish_results = self.store.batch_write_finish(keys=keys, res=[0] * len(keys))
        self.assertEqual(finish_results, [0] * len(keys))

        # 5) batch_add_lease.
        lease_results = self.store.batch_add_lease(keys=keys)
        self.assertEqual(lease_results, [0] * len(keys))

        # 6) batch_copy_layers read into zero-filled destination layers.
        dst_layers = []
        for k in range(len(keys)):
            layers = [torch.zeros(size=(BLOCK_SIZE,), dtype=torch.uint8, device="npu") for _ in range(NUM_LAYERS)]
            dst_layers.append(layers)

        read_ret = self.store.batch_copy_layers(
            gva_ptrs=gvas,
            buffer_ptrs=[[layer.data_ptr() for layer in layers] for layers in dst_layers],
            sizes=layer_sizes,
            direct=G2L,
        )
        self.assertEqual(read_ret, 0, f"batch_copy_layers read failed: {read_ret}")

        # 7) Verify each layer.
        for k in range(len(keys)):
            for l in range(NUM_LAYERS):
                self.assertTrue(
                    torch.equal(src_layers[k][l], dst_layers[k][l]),
                    f"layer mismatch at key={keys[k]} layer={l}",
                )

        # 8) batch_remove_lease.
        self.assertEqual(self.store.batch_remove_lease(keys=keys), 0)

        # Cleanup.
        self.store.remove_batch(keys)


class TestBatchWriteFinishEdgeCases(unittest.TestCase):
    """Edge cases for batch_write_finish."""

    @classmethod
    def setUpClass(cls):
        cls.store = DistributedObjectStore()
        ret = cls.store.init(device_count - 1)
        assert ret == 0, f"store.init failed: {ret}"

    @classmethod
    def tearDownClass(cls):
        cls.store.close()

    def _alloc_and_write(self, keys):
        """Helper: batch_alloc + batch_copy write (no finish)."""
        sizes = [BLOB_SIZE] * len(keys)
        gvas = self.store.batch_alloc(keys, sizes, media=MEDIA_HBM)
        for gva in gvas:
            self.assertNotEqual(gva, 0)
        src_tensors = [torch.full(size=(BLOB_SIZE,), fill_value=i + 1, dtype=torch.uint8, device="npu")
                       for i in range(len(keys))]
        write_ret = self.store.batch_copy(
            gva_ptrs=gvas,
            buffer_ptrs=[t.data_ptr() for t in src_tensors],
            sizes=sizes,
            direct=L2G,
        )
        self.assertEqual(write_ret, 0)
        return gvas, src_tensors

    def test_idempotent_batch_write_finish(self):
        """Calling batch_write_finish twice on the same keys should both return success."""
        keys = [f"idem-key-{i}" for i in range(2)]
        gvas, _ = self._alloc_and_write(keys)

        # First call: flips blob to READABLE.
        results1 = self.store.batch_write_finish(keys=keys, res=[0] * len(keys))
        self.assertEqual(results1, [0] * len(keys))

        # Second call: idempotent, blob already READABLE.
        results2 = self.store.batch_write_finish(keys=keys, res=[0] * len(keys))
        self.assertEqual(results2, [0] * len(keys))

        # After finish, writing again should fail (IsWritable false).
        src = torch.full(size=(BLOB_SIZE,), fill_value=99, dtype=torch.uint8, device="npu")
        rewrite_ret = self.store.batch_copy(
            gva_ptrs=gvas,
            buffer_ptrs=[src.data_ptr(), src.data_ptr()],
            sizes=[BLOB_SIZE, BLOB_SIZE],
            direct=L2G,
        )
        self.assertNotEqual(rewrite_ret, 0, "rewrite after finish should fail")

        self.store.remove_batch(keys)

    def test_write_finish_on_unknown_key(self):
        """batch_write_finish on a never-allocated key should return non-zero for that key."""
        results = self.store.batch_write_finish(keys=["nonexistent-key-xyz"], res=[0])
        self.assertEqual(len(results), 1)
        self.assertNotEqual(results[0], 0, "batch_write_finish on unknown key should return non-zero")

    def test_write_finish_with_fail_result(self):
        """batch_write_finish with res=FAIL should remove the blob from meta service."""
        keys = [f"fail-key-{i}" for i in range(2)]
        gvas, _ = self._alloc_and_write(keys)

        # Report write FAIL for all keys -> meta service removes blobs.
        fail_results = self.store.batch_write_finish(keys=keys, res=[1] * len(keys))
        self.assertEqual(fail_results, [0] * len(fail_results), "RPC itself should succeed")

        # After FAIL, batch_get_key_info should report invalid (size == 0).
        key_infos = self.store.batch_get_key_info(keys)
        for info in key_infos:
            self.assertEqual(info.size(), 0, "blob should be removed after FAIL write_finish")

        self.store.remove_batch(keys)

    def test_write_without_finish_is_not_readable(self):
        """batch_copy write alone does NOT make the blob readable; batch_get_key_info shows size==0."""
        keys = [f"unread-key-{i}" for i in range(2)]
        gvas, _ = self._alloc_and_write(keys)

        # Do NOT call batch_write_finish; blob is still ALLOCATED.
        key_infos = self.store.batch_get_key_info(keys)
        for info in key_infos:
            self.assertEqual(info.size(), 0, "blob should not be readable before batch_write_finish")

        self.store.remove_batch(keys)


class TestLeaseExpiry(unittest.TestCase):
    """Test lease TTL and expiry behavior."""

    @classmethod
    def setUpClass(cls):
        cls.store = DistributedObjectStore()
        ret = cls.store.init(device_count - 1)
        assert ret == 0, f"store.init failed: {ret}"

    @classmethod
    def tearDownClass(cls):
        cls.store.close()

    def test_short_lease_expiry(self):
        """After lease TTL expires, batch_copy read should fail."""
        import time

        keys = [f"lease-key-{i}" for i in range(2)]
        sizes = [BLOB_SIZE] * len(keys)
        gvas = self.store.batch_alloc(keys, sizes, media=MEDIA_HBM)
        for gva in gvas:
            self.assertNotEqual(gva, 0)

        src_tensors = [torch.full(size=(BLOB_SIZE,), fill_value=i + 1, dtype=torch.uint8, device="npu")
                       for i in range(len(keys))]
        self.store.batch_copy(
            gva_ptrs=gvas, buffer_ptrs=[t.data_ptr() for t in src_tensors], sizes=sizes, direct=L2G
        )
        self.store.batch_write_finish(keys=keys, res=[0] * len(keys))

        # Add lease with short TTL (100ms).
        lease_results = self.store.batch_add_lease(keys=keys, leaseTtlMs=100)
        self.assertEqual(lease_results, [0] * len(keys))

        # Wait for lease to expire.
        time.sleep(0.3)

        # Read should fail because lease expired.
        dst_tensors = [torch.zeros(size=(BLOB_SIZE,), dtype=torch.uint8, device="npu") for _ in range(len(keys))]
        read_ret = self.store.batch_copy(
            gva_ptrs=gvas, buffer_ptrs=[t.data_ptr() for t in dst_tensors], sizes=sizes, direct=G2L
        )
        self.assertNotEqual(read_ret, 0, "read should fail after lease expiry")

        self.store.remove_batch(keys)


class TestDramMediaPath(unittest.TestCase):
    """Test the DRAM media path with host-side buffers (COPY_H2G / COPY_G2H)."""

    @classmethod
    def setUpClass(cls):
        cls.store = DistributedObjectStore()
        ret = cls.store.init(device_count - 1)
        assert ret == 0, f"store.init failed: {ret}"

    @classmethod
    def tearDownClass(cls):
        cls.store.close()

    def test_dram_alloc_copy_finish_read(self):
        """batch_alloc(DRAM) -> batch_copy(H2G write) -> batch_write_finish -> batch_copy(G2H read)."""
        keys = [f"dram-key-{i}" for i in range(2)]
        sizes = [BLOB_SIZE] * len(keys)

        gvas = self.store.batch_alloc(keys, sizes, media=MEDIA_DRAM)
        for gva in gvas:
            self.assertNotEqual(gva, 0)

        # Use CPU (host DRAM) tensors.
        src_tensors = [torch.full(size=(BLOB_SIZE,), fill_value=i + 5, dtype=torch.uint8) for i in range(len(keys))]

        # Write: Host DRAM -> GVA.
        write_ret = self.store.batch_copy(
            gva_ptrs=gvas, buffer_ptrs=[t.data_ptr() for t in src_tensors], sizes=sizes, direct=H2G
        )
        self.assertEqual(write_ret, 0, f"batch_copy H2G write failed: {write_ret}")

        # Finish.
        finish_results = self.store.batch_write_finish(keys=keys, res=[0] * len(keys))
        self.assertEqual(finish_results, [0] * len(keys))

        # Add lease and read back.
        self.store.batch_add_lease(keys=keys)
        dst_tensors = [torch.zeros(size=(BLOB_SIZE,), dtype=torch.uint8) for _ in range(len(keys))]
        read_ret = self.store.batch_copy(
            gva_ptrs=gvas, buffer_ptrs=[t.data_ptr() for t in dst_tensors], sizes=sizes, direct=G2H
        )
        self.assertEqual(read_ret, 0, f"batch_copy G2H read failed: {read_ret}")

        for i in range(len(keys)):
            self.assertTrue(torch.equal(src_tensors[i], dst_tensors[i]), f"data mismatch at key {keys[i]}")

        self.store.batch_remove_lease(keys=keys)
        self.store.remove_batch(keys)


if __name__ == "__main__":
    unittest.main()
