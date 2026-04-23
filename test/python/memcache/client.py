# Copyright (c) Huawei Technologies Co., Ltd. 2025-2026. All rights reserved.
import ast
import json
import logging
import socket
import time
import re
from typing import List
from functools import wraps

from Lib.MemFabricHybrid.memcache.key_info import KeyInfo

DEFAULT_TIMEOUT = 100


def try_return_int(func):
    @wraps(func)
    def wrapper(*args, **kwargs):
        ret = func(*args, **kwargs)
        try:
            return int(ret)
        except ValueError:
            return ret

    return wrapper


def try_return_literal(func):
    @wraps(func)
    def wrapper(*args, **kwargs):
        ret = func(*args, **kwargs)
        try:
            return ast.literal_eval(ret)
        except SyntaxError as e:
            raise RuntimeError(ret) from e

    return wrapper


class TestClient:
    def __init__(self, ip, port):
        self._client = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self._client.connect((ip, int(port)))
        self._client.settimeout(DEFAULT_TIMEOUT)

    def __del__(self):
        self._client.close()

    def execute(self, cmd: str, args: list = None):
        request = {
            "cmd": cmd,
            "args": args if args else []
        }
        self._send_request(json.dumps(request))
        response = self._read_response()
        return response

    @try_return_int
    def init_mmc(self):
        return self.execute("init_mmc")

    @try_return_int
    def close_mmc(self):
        return self.execute("close_mmc")

    @try_return_int
    def get_local_service_id(self):
        return self.execute("get_local_service_id")

    @try_return_int
    def put(self, key, value: bytes, replica_num: int = None, preferred_ranks: List[int] = None):
        return self.execute("put", [key, value.decode('utf-8'), replica_num, preferred_ranks])

    def get(self, key) -> bytes:
        return self.execute("get", [key]).encode('utf-8')

    @try_return_int
    def put_batch(self, keys: List[str], values: List[bytes], replica_num: int = None,
                  preferred_ranks: List[int] = None):
        if values:
            values = [val.decode('utf-8') for val in values]
        return self.execute("put_batch", [keys, values, replica_num, preferred_ranks])

    def get_batch(self, keys: List[str]) -> List[bytes]:
        pattern = r"b'([^']*)'"
        res = self.execute("get_batch", [keys])
        byte_strings = re.findall(pattern, res)
        result = [bytes(res, 'utf-8') for res in byte_strings]
        return result

    @try_return_literal
    def put_from(self, key, size: int, media: int = 0, replica_num: int = None, preferred_ranks: List[int] = None):
        return self.execute("put_from", [key, size, media, replica_num, preferred_ranks])

    @try_return_literal
    def get_into(self, key, size: int, media: int = 0):
        return self.execute("get_into", [key, size, media])

    @try_return_literal
    def batch_get_into(self, keys: List[str], sizes: List[int], media: int = 0):
        return self.execute("batch_get_into", [keys, sizes, media])

    @try_return_literal
    def batch_put_from(self, keys: List[str], sizes: List[int], media: int = 0, replica_num: int = None,
                       preferred_ranks: List[int] = None):
        return self.execute("batch_put_from", [keys, sizes, media, replica_num, preferred_ranks])

    @try_return_literal
    def put_from_layers(self, key: str, sizes: List[int], media: int, replica_num: int = None,
                        preferred_ranks: List[int] = None):
        return self.execute("put_from_layers", [key, sizes, media, replica_num, preferred_ranks])

    @try_return_literal
    def get_into_layers(self, key: str, sizes: List[int], media: int):
        return self.execute("get_into_layers", [key, sizes, media])

    @try_return_literal
    def batch_put_from_layers(self, keys: List[str], sizes: List[List[int]], media: int, replica_num: int = None,
                              preferred_ranks: List[int] = None):
        return self.execute("batch_put_from_layers", [keys, sizes, media, replica_num, preferred_ranks])

    @try_return_literal
    def batch_get_into_layers(self, keys: List[str], sizes: List[List[int]], media: int):
        return self.execute("batch_get_into_layers", [keys, sizes, media])

    @try_return_int
    def is_exist(self, key):
        return self.execute("is_exist", [key])

    @try_return_literal
    def batch_is_exist(self, keys):
        return self.execute("batch_is_exist", [keys])

    @try_return_int
    def remove(self, key):
        return self.execute("remove", [key])

    @try_return_literal
    def remove_batch(self, keys):
        return self.execute("remove_batch", [keys])

    @try_return_int
    def remove_all(self):
        return self.execute("remove_all")

    def get_key_info(self, key) -> KeyInfo:
        return KeyInfo.from_string(self.execute("get_key_info", [key]))

    def batch_get_key_info(self, keys: list) -> List[KeyInfo]:
        pattern = r"loc:\S*,? type:\S*,? blobNum:\d+, size:\d+"
        key_info_list = self.execute("batch_get_key_info", [keys])
        key_info_list = re.findall(pattern, key_info_list)
        return [KeyInfo.from_string(key_info) for key_info in key_info_list]

    # ---- 本地 setup 适配：逐字段覆盖 + setup()，与旧的"配置文件 + 环境变量"路径并存 ----
    # MetaService 由测试驱动脚本自行用 multiprocessing 拉起，不在此处适配

    @try_return_int
    def set_local_config(self, key: str, value):
        ret = self.execute("set_local_config", [key, value])
        logging.info("set_local_config %s=%s -> %s", key, value, ret)
        return ret

    @try_return_int
    def set_local_configs(self, config_map: dict):
        """
        批量设置 LocalConfig 字段：用例侧只需准备一个 {key: value, ...} dict，
        即可一次 RPC 完成多字段下发，避免逐项 set 调用堆叠。
        """
        ret = self.execute("set_local_configs", [config_map])
        logging.info("set_local_configs %s -> %s", config_map, ret)
        return ret

    def local_config_str(self) -> str:
        # 同时打印 + 返回，既方便用例直接调用查看，也支持后续断言
        cfg_str = self.execute("local_config_str")
        logging.info("local_config_str:\n%s", cfg_str)
        return cfg_str

    @try_return_int
    def setup_mmc(self):
        return self.execute("setup_mmc")

    def _send_request(self, request: str):
        self._client.sendall(f"{request}\0".encode('utf-8'))

    def _read_response(self, timeout=120, chunk_size=1024) -> str:
        buffer_list = []
        start_time = time.time()

        while time.time() - start_time < timeout:
            data = self._client.recv(chunk_size)
            if not data:
                continue
            buffer_list.append(data)
            if b'\0' in data:
                return b''.join(buffer_list).decode('utf-8').rstrip('\0')
            time.sleep(0.01)
        raise TimeoutError("未能在指定时间内收到响应")

        # self.logStep("S2.拉起local service进程")
        # local_log = self.start_test_server(config_path=self.LOCAL_CONFIG, port=self.test_port)
        # client = self.get_test_client(port=self.test_port)
        #
        # ret = client.set_local_config("meta_service_url", "tcp://127.0.0.1:5211")
        # self.assertEqual(ret, 0)
        # client.set_local_config("config_store_url", "tcp://127.0.0.1:6211")
        # client.set_local_config("hcom_url", f"tcp://{self.rdma_ip}:7211")
        # client.set_local_config("client_timeout_seconds", 333)
        #
        # client.local_config_str()
        # client.setup_mmc()
        #
        # res = client.init_mmc()