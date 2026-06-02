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

"""
RFC #1527 KV Cache 事件 E2E 订阅/校验脚本。

线格式（与 C++ ZmqPubTransport / SerializeEventBatch 严格对齐）：
  ZMQ 三帧:  [空 topic] [8 字节大端序列号 seq] [msgpack payload]
  payload :  [batch_timestamp_ms(u64), [event_map, ...], dp_rank(u32)]
  event_map 字段（RFC #1527）:
    event_id, timestamp, event_type("stored"/"removed"/"cleared"),
    (type 旧字段，emit_legacy_compat 开启时), model_name, block_size,
    additional_salt, lora_name, tenant_id, backend_id, medium, dp_rank,
    stored/removed 额外: seq_hashes(+block_hashes), base_block_idx,
    stored 还有: parent_hash, token_ids(+parent_block_hash)

校验的不变量（对应 plan 第十节 Phase 3 E2E 目标）：
  1. ZMQ 帧序列号 seq 单调递增（发布端 nextZmqSequence_ 从 1 起）。
  2. 每个 (backend_id, medium) 流的 event_id 连续单调、无空洞、无重复
     （发布端 NextEventId 每流从 0 起 counter++，消费端按 consecutive 处理）。
  3. 降级搬迁可观测：同一 seq_hash 出现 removed(mediumA) 与 stored(mediumB) 配对。
  4. 可选：通过 HTTP /kv_events/status 交叉核对 published/dropped/skipped 统计。

两种模式：
  subscribe  连接真实 MetaService 的 ZMQ PUB 端点，实时校验并在结束时出报告。
  selftest   本地起 PUB，合成同样线格式的事件流自检解析+校验逻辑（无需 MetaService）。

依赖：pyzmq、msgpack（见文件末尾安装说明）。
"""

import argparse
import json
import struct
import sys
import threading
import time
import urllib.request
from collections import defaultdict

try:
    import zmq
except ImportError:  # pragma: no cover
    sys.stderr.write("缺少 pyzmq，请先安装：pip install pyzmq\n")
    raise

try:
    import msgpack
except ImportError:  # pragma: no cover
    sys.stderr.write("缺少 msgpack，请先安装：pip install msgpack\n")
    raise


# --------------------------------------------------------------------------- #
# 解码：三帧 -> (seq, [event_dict, ...])
# --------------------------------------------------------------------------- #
def decode_frames(frames):
    """将 ZMQ 三帧解码为 (seq, batch_timestamp_ms, [event_dict,...], dp_rank)。"""
    if len(frames) != 3:
        raise ValueError(f"期望 3 帧，实际 {len(frames)} 帧")
    _topic, seq_bytes, payload = frames
    if len(seq_bytes) != 8:
        raise ValueError(f"seq 帧应为 8 字节，实际 {len(seq_bytes)}")
    seq = struct.unpack(">Q", seq_bytes)[0]  # 大端 u64
    outer = msgpack.unpackb(payload, raw=False, strict_map_key=False)
    if not isinstance(outer, list) or len(outer) != 3:
        raise ValueError(f"payload 应为 [ts, [events], dp_rank]，实际 {type(outer)} len={len(outer) if isinstance(outer, list) else 'NA'}")
    batch_ts, events, dp_rank = outer
    if not isinstance(events, list):
        raise ValueError("payload[1] 应为 events 列表")
    return seq, batch_ts, events, dp_rank


# --------------------------------------------------------------------------- #
# 校验器：累积事件并检测不变量
# --------------------------------------------------------------------------- #
class Validator:
    def __init__(self, verbose=False):
        self.verbose = verbose
        self.total_events = 0
        self.total_batches = 0
        self.count_by_type = defaultdict(int)
        # ZMQ 帧序列号单调性
        self.last_seq = None
        self.seq_regressions = 0
        # 每 (backend_id, medium) 流的 event_id 期望值与统计
        self.next_event_id = {}          # stream -> 期望的下一个 event_id
        self.stream_count = defaultdict(int)
        self.stream_max_id = {}
        self.gaps = []                   # (stream, expected, got)
        self.duplicates = []             # (stream, event_id)
        self.regressions = []            # (stream, expected, got)
        # 每 (seq_hash, backend) 的 stored/removed 介质集合，用于顺序无关地观测降级
        # （真实 MoveBlob 先发 stored(dst) 再发 removed(src)）。
        self.stored_media = defaultdict(set)   # (seq_hash, backend) -> {medium}
        self.removed_media = defaultdict(set)  # (seq_hash, backend) -> {medium}
        self.tiering_transitions = []          # (seq_hash, backend, from_medium, to_medium)
        self._tiering_seen = set()             # 去重 (seq_hash, backend, frm, to)

    def on_batch(self, seq, events):
        self.total_batches += 1
        if self.last_seq is not None and seq <= self.last_seq:
            self.seq_regressions += 1
            print(f"[WARN] ZMQ seq 非递增: 上一个={self.last_seq} 当前={seq}")
        self.last_seq = seq
        for ev in events:
            self._on_event(ev)

    def _on_event(self, ev):
        self.total_events += 1
        etype = ev.get("event_type", "?")
        self.count_by_type[etype] += 1

        if etype == "cleared":
            if self.verbose:
                print(f"[cleared] backend={ev.get('backend_id')} medium={ev.get('medium')} event_id={ev.get('event_id')}")
            return

        backend = ev.get("backend_id")
        medium = ev.get("medium")
        event_id = ev.get("event_id")
        seq_hashes = ev.get("seq_hashes") or []
        stream = (backend, medium)
        self.stream_count[stream] += 1
        self.stream_max_id[stream] = max(self.stream_max_id.get(stream, -1), event_id if event_id is not None else -1)

        # event_id 连续性校验
        expected = self.next_event_id.get(stream, 0)
        if event_id == expected:
            self.next_event_id[stream] = expected + 1
        elif event_id is None:
            pass
        elif event_id > expected:
            self.gaps.append((stream, expected, event_id))
            self.next_event_id[stream] = event_id + 1
        else:  # event_id < expected
            # 可能重复，或乱序回退
            if event_id == expected - 1:
                self.duplicates.append((stream, event_id))
            else:
                self.regressions.append((stream, expected, event_id))

        # 降级观测（顺序无关）：同一 (seq_hash, backend) 同时存在 removed(mA) 与 stored(mB)
        # 且 mA != mB，即判定一次 mA -> mB 的降级搬迁。
        for sh in seq_hashes:
            sk = (sh, backend)
            if etype == "stored":
                self.stored_media[sk].add(medium)
            elif etype == "removed":
                self.removed_media[sk].add(medium)
            for frm in self.removed_media.get(sk, ()):
                for to in self.stored_media.get(sk, ()):
                    if frm != to and (sh, backend, frm, to) not in self._tiering_seen:
                        self._tiering_seen.add((sh, backend, frm, to))
                        self.tiering_transitions.append((sh, backend, frm, to))

        if self.verbose:
            print(f"[{etype}] id={event_id} backend={backend} medium={medium} seq_hashes={seq_hashes}")

    # ---- 报告 ---- #
    def report(self, http_status=None):
        print("\n================ KV Events E2E 校验报告 ================")
        print(f"批次总数        : {self.total_batches}")
        print(f"事件总数        : {self.total_events}")
        for t, c in sorted(self.count_by_type.items()):
            print(f"  - {t:<8}: {c}")
        print(f"ZMQ seq 回退次数: {self.seq_regressions}")
        print(f"事件流数 (backend,medium): {len(self.stream_count)}")
        for stream, c in sorted(self.stream_count.items(), key=lambda x: str(x[0])):
            print(f"  - {stream}: count={c} max_event_id={self.stream_max_id.get(stream)}")
        print(f"event_id 空洞    : {len(self.gaps)}  {self.gaps[:5]}")
        print(f"event_id 重复    : {len(self.duplicates)}  {self.duplicates[:5]}")
        print(f"event_id 乱序回退: {len(self.regressions)}  {self.regressions[:5]}")
        print(f"观测到的降级搬迁 : {len(self.tiering_transitions)}")
        for (sh, backend, frm, to) in self.tiering_transitions[:10]:
            print(f"  - seq_hash={sh} backend={backend} {frm} -> {to}")

        if http_status is not None:
            print("\n---- /kv_events/status 交叉核对 ----")
            print(json.dumps(http_status, indent=2, ensure_ascii=False))
            published = http_status.get("published_events")
            if published is not None and self.total_events > published:
                print(f"[WARN] 收到事件数({self.total_events}) > 发布端 published_events({published})，异常")

        ok = (self.seq_regressions == 0 and not self.gaps and not self.regressions)
        print("\n结果: " + ("PASS" if ok else "FAIL"))
        print("======================================================\n")
        return ok


# --------------------------------------------------------------------------- #
# HTTP 状态拉取
# --------------------------------------------------------------------------- #
def fetch_status(status_url, timeout=3):
    try:
        req = urllib.request.Request(status_url)
        # 绕过 http_proxy，避免本机 127.0.0.1 被代理到 7890 导致 502。
        opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        with opener.open(req, timeout=timeout) as resp:
            return json.loads(resp.read().decode("utf-8"))
    except Exception as exc:  # noqa: BLE001
        print(f"[WARN] 拉取状态失败 {status_url}: {exc}")
        return None


# --------------------------------------------------------------------------- #
# subscribe 模式
# --------------------------------------------------------------------------- #
def run_subscribe(args):
    ctx = zmq.Context.instance()
    sub = ctx.socket(zmq.SUB)
    sub.setsockopt(zmq.SUBSCRIBE, b"")  # 订阅全部
    sub.setsockopt(zmq.RCVHWM, 100000)
    sub.connect(args.endpoint)
    print(f"已连接 {args.endpoint}，订阅全部 topic。等待事件 {args.duration}s "
          f"(Ctrl+C 提前结束)...")
    # ZMQ PUB/SUB 慢加入：给连接与订阅传播留时间。真实负载应在本脚本就绪后再触发。
    time.sleep(args.settle)

    validator = Validator(verbose=args.verbose)
    poller = zmq.Poller()
    poller.register(sub, zmq.POLLIN)
    deadline = time.time() + args.duration
    try:
        while time.time() < deadline:
            socks = dict(poller.poll(timeout=200))
            if sub in socks:
                frames = sub.recv_multipart()
                try:
                    seq, _ts, events, _dp = decode_frames(frames)
                    validator.on_batch(seq, events)
                except Exception as exc:  # noqa: BLE001
                    print(f"[ERROR] 解码失败: {exc}")
            if args.expect_events and validator.total_events >= args.expect_events:
                print(f"已收到期望事件数 {args.expect_events}，提前结束。")
                break
    except KeyboardInterrupt:
        print("\n收到 Ctrl+C，结束订阅。")
    finally:
        sub.close(linger=0)

    http_status = fetch_status(args.status_url) if args.status_url else None
    ok = validator.report(http_status)

    if args.expect_events and validator.total_events < args.expect_events:
        print(f"[FAIL] 期望至少 {args.expect_events} 个事件，实际 {validator.total_events}")
        ok = False
    return 0 if ok else 1


# --------------------------------------------------------------------------- #
# selftest 模式：本地合成同样线格式自检
# --------------------------------------------------------------------------- #
def _build_event(event_id, etype, backend, medium, seq_hash, model="llama-3.1-8b",
                 block_size=64, dp_rank=0, legacy=True):
    """构造一个与 C++ EmitEventMapFields 字段对齐的 event map。"""
    ev = {
        "event_id": event_id,
        "timestamp": int(time.time() * 1000),
        "event_type": etype,
    }
    if legacy:
        ev["type"] = {"stored": "BlockStored", "removed": "BlockRemoved",
                      "cleared": "AllBlocksCleared"}[etype]
    ev["model_name"] = model
    ev["block_size"] = block_size
    ev["additional_salt"] = None
    ev["lora_name"] = None
    ev["tenant_id"] = "default"
    ev["backend_id"] = backend
    ev["medium"] = medium
    ev["dp_rank"] = dp_rank
    if etype == "cleared":
        return ev
    ev["seq_hashes"] = [seq_hash]
    if legacy:
        ev["block_hashes"] = [seq_hash]
    ev["base_block_idx"] = None
    if etype == "stored":
        ev["parent_hash"] = None
        ev["token_ids"] = None
        if legacy:
            ev["parent_block_hash"] = None
    return ev


def _pack_batch(events, dp_rank=0):
    """打包成 payload = [ts, [events], dp_rank]（msgpack）。"""
    outer = [int(time.time() * 1000), events, dp_rank]
    return msgpack.packb(outer, use_bin_type=True)


def run_selftest(args):
    endpoint = "tcp://127.0.0.1:{}".format(args.selftest_port)
    ctx = zmq.Context.instance()
    pub = ctx.socket(zmq.PUB)
    pub.bind(endpoint)
    sub = ctx.socket(zmq.SUB)
    sub.setsockopt(zmq.SUBSCRIBE, b"")
    sub.connect(endpoint)
    time.sleep(0.3)  # 慢加入

    # 构造场景：
    #  - npu-0 在 dram 上 stored 三个前缀 (event_id 0,1,2)
    #  - 降级：seq_hash=1001 从 dram 换到 hbm => removed(dram) + stored(hbm)
    #  - 主动删除 seq_hash=1000 => removed(dram)
    batches = []
    e_dram = 0  # (npu-0, dram) 流计数
    e_hbm = 0   # (npu-0, hbm) 流计数

    b1 = [
        _build_event(e_dram + 0, "stored", "npu-0", "dram", 1000),
        _build_event(e_dram + 1, "stored", "npu-0", "dram", 1001),
        _build_event(e_dram + 2, "stored", "npu-0", "dram", 1002),
    ]
    e_dram += 3
    batches.append(b1)

    # 降级 seq_hash=1001: 先 stored 到 hbm，再 removed dram（顺序不影响配对检测）
    b2 = [
        _build_event(e_hbm + 0, "stored", "npu-0", "hbm", 1001),
        _build_event(e_dram + 0, "removed", "npu-0", "dram", 1001),
    ]
    e_hbm += 1
    e_dram += 1
    batches.append(b2)

    # 主动删除 1000
    b3 = [_build_event(e_dram + 0, "removed", "npu-0", "dram", 1000)]
    e_dram += 1
    batches.append(b3)

    # 退出 cleared
    b4 = [_build_event(0, "cleared", "npu-0", "", 0)]
    batches.append(b4)

    seq = 1
    for b in batches:
        frames = [b"", struct.pack(">Q", seq), _pack_batch(b)]
        # PUB 慢加入下重发几次直到 SUB 收到（仅自检需要）
        pub.send_multipart(frames)
        seq += 1
        time.sleep(0.02)

    validator = Validator(verbose=True)
    poller = zmq.Poller()
    poller.register(sub, zmq.POLLIN)
    received = 0
    deadline = time.time() + 3
    expected_batches = len(batches)
    while time.time() < deadline and received < expected_batches:
        socks = dict(poller.poll(timeout=200))
        if sub in socks:
            frames = sub.recv_multipart()
            s, _ts, events, _dp = decode_frames(frames)
            validator.on_batch(s, events)
            received += 1

    pub.close(linger=0)
    sub.close(linger=0)

    ok = validator.report()
    # 自检断言：应观测到 1 次降级(dram->hbm)，无空洞/回退，cleared=1
    expect_ok = (
        len(validator.tiering_transitions) == 1
        and validator.tiering_transitions[0][2] == "dram"
        and validator.tiering_transitions[0][3] == "hbm"
        and not validator.gaps
        and not validator.regressions
        and validator.count_by_type.get("cleared") == 1
        and validator.count_by_type.get("stored") == 4
        and validator.count_by_type.get("removed") == 2
    )
    print("自检断言: " + ("PASS" if expect_ok else "FAIL"))
    return 0 if (ok and expect_ok) else 1


# --------------------------------------------------------------------------- #
def main():
    parser = argparse.ArgumentParser(description="RFC #1527 KV Cache 事件 E2E 订阅/校验")
    sub = parser.add_subparsers(dest="mode", required=True)

    p_sub = sub.add_parser("subscribe", help="订阅真实 MetaService 并校验")
    p_sub.add_argument("--endpoint", required=True,
                       help="ZMQ PUB 端点，如 tcp://127.0.0.1:5557")
    p_sub.add_argument("--duration", type=float, default=30.0, help="最长订阅秒数")
    p_sub.add_argument("--settle", type=float, default=1.0, help="连接稳定等待秒数(慢加入)")
    p_sub.add_argument("--expect-events", type=int, default=0,
                       help="期望至少收到的事件数；达到即提前结束，未达到则 FAIL")
    p_sub.add_argument("--status-url", default="",
                       help="可选 HTTP 状态端点，如 http://127.0.0.1:8080/kv_events/status")
    p_sub.add_argument("--verbose", action="store_true", help="打印每条事件")

    p_self = sub.add_parser("selftest", help="本地合成事件自检解析+校验逻辑")
    p_self.add_argument("--selftest-port", type=int, default=5599)

    args = parser.parse_args()
    if args.mode == "subscribe":
        return run_subscribe(args)
    if args.mode == "selftest":
        return run_selftest(args)
    parser.print_help()
    return 2


if __name__ == "__main__":
    sys.exit(main())
