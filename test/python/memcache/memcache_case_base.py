# Copyright (c) Huawei Technologies Co., Ltd. 2025-2026. All rights reserved.
import re
import time
from typing import List

from UniAutos.TestEngine.Case import Case

from Lib.MemFabricHybrid.memcache.common import get_nodes, run_cmd_in_container
from Lib.MemFabricHybrid.global_var import (mmc_container_name, memcache_bin_dir, memcache_lib_dir, memcache_log_dir,
                                            default_meta_service_config, default_local_service_config, rdma_ip_table,
                                            memcache_test_server_dir, memcache_env_script, memfabric_env_script,
                                            memfabric_test_server_dir, memcache_test_benchmark_dir)
from Lib.MemFabricHybrid.memcache.client import TestClient
from Lib.MemFabricHybrid.memcache.ptracer import P_TRACER_DIR
from Lib.MemFabricHybrid.memcache.smem_bm_client import BmTestClient


IP_REGEX = re.compile("\d+\.\d+\.\d+\.\d+")


class MmcCaseBase(Case):
    def __init__(self, parameters):
        super().__init__(parameters)
        self.nodes = get_nodes(self.resource)  # 根据testbed创建ssh对象，可直接使用self.nodes[0]下发命令
        self.node = self.nodes[0]
        self.ips = {index: value.localIP for index, value in enumerate(self.nodes)}
        self.ip = self.ips[0]
        self.container_name = mmc_container_name
        self.rdma_ip = self.get_rdma_ipv4()

    def start_metaservice(self, config_path: str = default_meta_service_config, node_index=0) -> str:
        """
        start metaservice inside container environment,
        return the path to the start log file
        """
        cmds = [
            f"source {memcache_env_script};source {memfabric_env_script};export MMC_META_CONFIG_PATH={config_path};"
            f"cd {memcache_bin_dir};python3 -c 'from memcache_hybrid import MetaService; MetaService.main()' > start.log 2>&1 &",
            "#", "exit"
        ]
        run_cmd_in_container(self.nodes[node_index], self.container_name, cmds)
        return f"{memcache_bin_dir}/start.log"

    @staticmethod
    def _build_meta_service_setup_py_code(config_map: dict = None) -> str:
        """
        生成 setup 风格启动 meta service 的单行 python 源码（用于 python3 -c）。
        - 用 repr 序列化属性名/值，避免特殊字符破坏外层 shell 字符串
        - 各语句以 "; " 拼接，便于在一行里执行
        """
        config_map = config_map or {}
        set_attr_stmts = "; ".join(
            f"setattr(config, {k!r}, {v!r})" for k, v in config_map.items()
        )
        parts = [
            "from memcache_hybrid import MetaConfig, MetaService",
            "config = MetaConfig()",
        ]
        if set_attr_stmts:
            parts.append(set_attr_stmts)
        parts.extend([
            "ret = MetaService.setup(config)",
            "assert ret == 0, f'setup meta config failed: {ret}'",
            "MetaService.main()",
        ])
        return "; ".join(parts)

    def start_metaservice_with_config(self, config_map: dict = None, node_index=0) -> str:
        """
        setup 风格启动 meta service：在容器子进程里直接构造 MetaConfig，
        按 config_map 逐字段覆盖默认值后调用 MetaService.setup + MetaService.main，
        不再依赖配置文件 + MMC_META_CONFIG_PATH 环境变量。

        与 client 侧 set_local_config + setup_mmc 的 Local 风格对称，作为
        测试用例可选的范例入口。

        config_map 的 key 应使用 MetaConfig 的属性名（不带 "ock.mmc." 前缀），
        例如 meta_service_url、config_store_url、metrics_url 等；value 直接按
        Python 类型给出（str/int/bool）。返回 metaservice 启动日志路径。
        """
        py_code = self._build_meta_service_setup_py_code(config_map)
        # 外层 shell 用双引号，内层 repr 序列化结果用单引号，避免引号冲突
        cmds = [
            f"source {memcache_env_script};source {memfabric_env_script};"
            f"cd {memcache_bin_dir};"
            f'python3 -c "{py_code}" > start.log 2>&1 &',
            "#", "exit"
        ]
        run_cmd_in_container(self.nodes[node_index], self.container_name, cmds)
        return f"{memcache_bin_dir}/start.log"

    def stop_metaservice(self, process_id=None, signal=9, node_index=0):
        if signal:
            signal_arg = f"-{signal}"
        else:
            signal_arg = ""
        pattern = r"python3.*memcache_hybrid.*MetaService\.main"
        if process_id:
            kill = f"kill {signal_arg} {process_id}"
        else:
            kill = f"pkill -f '{pattern}' {signal_arg}"
        cmds = [kill, "#", "exit"]
        run_cmd_in_container(self.nodes[node_index], self.container_name, cmds)

    def start_test_server(self, config_path=default_local_service_config, port: int = 10000, device_id=7, node_index=0):
        """
        the method to start a python client encapsulated inside a mocker server
        (see memfabric_hybrid/test/python/memcache/mock_server/server.py)
        """
        output_log = f"{self.__class__.__name__}-{port}.log"
        cmds = [
            # f"export MMC_LOCAL_CONFIG_PATH={config_path};"
            f"source {memcache_env_script};source {memfabric_env_script};"
            f"cd {memcache_test_server_dir};"
            f"nohup python3 server.py {self.ips[node_index]} {port} {device_id} > {output_log} 2>&1 &",
            "#", "exit"
        ]
        run_cmd_in_container(self.nodes[node_index], self.container_name, cmds)
        return f"{memcache_test_server_dir}/{output_log}"

    def start_bm_test_server(self, config_path=default_local_service_config, port: int = 10000, device_id=0,
                             rank_id=0, node_index=0):
        """
        the method to start a python client encapsulated inside a mocker server
        (see memfabric_hybrid/test/python/memcache/mock_server/server.py)
        """
        output_log = f"{self.__class__.__name__}-{port}.log"
        cmds = [
            f"export MMC_LOCAL_CONFIG_PATH={config_path};"
            f"export LD_LIBRARY_PATH=$LD_LIBRARY_PATH:{memcache_lib_dir};"
            f"cd {memfabric_test_server_dir};"
            f"nohup python3 smem_bm_server.py {self.ips[node_index]} {port} {device_id} {rank_id} > {output_log} 2>&1 &",
            "#", "exit"
        ]
        run_cmd_in_container(self.nodes[node_index], self.container_name, cmds)
        return f"{memfabric_test_server_dir}/{output_log}"

    def stop_test_server(self, process_id=None, signal=9, node_index=0):
        """
        stop the specified test server
        """
        if signal:
            signal_arg = f"-{signal}"
        else:
            signal_arg = ""
        pattern = r"python3 server.py"
        if process_id:
            kill = f"kill {signal_arg} {process_id}"
        else:
            kill = f"pkill -f '{pattern}' {signal_arg}"
        cmds = [kill, "#", "exit"]
        run_cmd_in_container(self.nodes[node_index], self.container_name, cmds)

    def stop_bm_test_server(self):
        """
        Stop all benchmark test servers running smem_bm_server.py
        """
        for node in self.nodes:
            kill_cmd = [
                "pkill -f 'python3.*smem_bm_server\\.py' -9",
                "#",  # Required for command sequence
                "exit"
            ]
            try:
                run_cmd_in_container(node, self.container_name, kill_cmd)
            except Exception as e:
                raise RuntimeError(f"Failed to stop processes on node {node}: {str(e)}") from e

    def get_test_client(self, port=10000, timeout=10, node_index=0) -> TestClient:
        start_time = time.time()
        while time.time() < start_time + timeout:
            try:
                return TestClient(self.ips[node_index], port)
            except ConnectionRefusedError:
                time.sleep(1)
        raise RuntimeError(f"failed to connect to [{self.ips[node_index]}:{port}] on {timeout} seconds")

    def get_bm_test_client(self, port=10000, timeout=10, node_index=0) -> BmTestClient:
        start_time = time.time()
        while time.time() < start_time + timeout:
            try:
                return BmTestClient(self.ips[node_index], port)
            except ConnectionRefusedError:
                time.sleep(1)
        raise RuntimeError(f"failed to connect to [{self.ips[node_index]}:{port}] on {timeout} seconds")

    def generate_new_config(self, src_path, dst_path, config_map: dict, node_index=0):
        cmds = [
            f"cp {src_path} {dst_path}",
            "#", "exit"
        ]
        run_cmd_in_container(self.nodes[node_index], self.container_name, cmds)

        seds = []
        for k, v in config_map.items():
            seds.append(f"sed -i 's|.*{k} =.*|{k} = {v}|g' {dst_path}")

        cmds = [
            ";".join(seds),
            "#", "exit"
        ]
        run_cmd_in_container(self.nodes[node_index], self.container_name, cmds)

    def check_keyword_in_log(self, log_path, keyword, timeout=10, node_index=0) -> bool:
        start_time = time.time()
        while time.time() < start_time + timeout:
            cmds = [
                f'grep "{keyword}" {log_path}',
                "#", "exit"
            ]
            res = run_cmd_in_container(self.nodes[node_index], self.container_name, cmds)
            stdout = res.get("stdout")
            if stdout and keyword in stdout:
                return True
        return False

    def clear_mmc_log(self, node_index=0):
        cmds = [
            f'rm {memcache_log_dir}/*.log',
            "#", "exit"
        ]
        run_cmd_in_container(self.nodes[node_index], self.container_name, cmds)

    def clear_ptracer_logs(self, node_index=0):
        cmds = [
            f'rm {P_TRACER_DIR}/*.dat',
            "#", "exit"
        ]
        run_cmd_in_container(self.nodes[node_index], self.container_name, cmds)

    def get_process_id(self, process_name, node_index=0):
        cmds = [
            f'ps -ef | grep "{process_name}" | grep -v grep',
            "#", "exit"
        ]
        res = run_cmd_in_container(self.nodes[node_index], self.container_name, cmds)
        stdout = res.get("stdout")
        if not stdout:
            return None
        lines = stdout.split("\n")
        for line in lines:
            if process_name in line and "grep" not in line:
                return line.split()[1]
        return None

    def read_file(self, file_path, node_index=0) -> List[str]:
        cmds = [
            f"cat {file_path}",
            "#", "exit"
        ]
        res = run_cmd_in_container(self.nodes[node_index], self.container_name, cmds)
        stdout = res.get("stdout")
        if not stdout:
            return []
        lines = stdout.split("\n")
        return lines[1:-3]

    def get_rdma_ipv4(self, node_index=0):
        ip = self.ips[node_index]

        cached_rdma_ip = rdma_ip_table.get(ip)
        if cached_rdma_ip:
            return cached_rdma_ip
        else:
            rdma_ip_table[ip] = self._get_rdma_ipv4(node_index)
            return rdma_ip_table[ip]

    def start_benchmark_metaservice(self, config_path: str = default_meta_service_config, node_index=0) -> str:
        """
        start metaservice inside container environment,
        return the path to the start log file
        """
        cmds = [
            f"source {memcache_env_script};source {memfabric_env_script};export MMC_META_CONFIG_PATH={config_path};"
            f"cd {memcache_test_benchmark_dir};nohup bash bench_start_meta.sh > start.log 2>&1 &",
            "#", "exit"
        ]
        run_cmd_in_container(self.nodes[node_index], self.container_name, cmds)
        return f"{memcache_test_benchmark_dir}/start.log"

    def start_benchmark(self, node_index=0, config_path=default_local_service_config, op_type: str = "write", process_cnt=1,
                          batch=1, size=1024, iter_count=100, tensor_type=1,
                          local_type="npu", env_map=None):
        """
        the method to start a python client encapsulated inside a mocker server
        (see memfabric_hybrid/test/python/memcache/mock_server/server.py)
        """
        output_log = f"{self.__class__.__name__}-{op_type}.log"
        backend = "memcache"

        if env_map is None:
            env_map = {}

        cmds = [
            f"{''.join(f'export {k}={v};' for k, v in env_map.items())}"
            f"export MMC_LOCAL_CONFIG_PATH={config_path};"
            f"source {memcache_env_script};source {memfabric_env_script};"
            f"cd {memcache_test_benchmark_dir};"
            f"nohup bash bench_start.sh -t {op_type} -p {process_cnt} -b {batch} -s {size} -n {iter_count} -d {tensor_type} -e {backend} -l {local_type} > {output_log} 2>&1 &",
            "#", "exit"
        ]
        run_cmd_in_container(self.nodes[node_index], self.container_name, cmds)
        return f"{memcache_test_benchmark_dir}/{output_log}"

    def stop_benchmark(self, process_id=None, signal=9, node_index=0):
        """
        stop the specified test server
        """
        if signal:
            signal_arg = f"-{signal}"
        else:
            signal_arg = ""
        if process_id:
            kill = f"kill {signal_arg} {process_id}"
        else:
            kill = f"pkill {signal_arg} python3"
        cmds = [
            f"cd {memcache_test_benchmark_dir};"
            f"nohup bash bench_kill_all.sh &",
            "#", "exit"
        ]
        run_cmd_in_container(self.nodes[node_index], self.container_name, cmds)

    def get_perf_result_from_log(self, log_path, keyword, timeout=10, node_index=0, process_cnt=None) -> list:
        start_time = time.time()
        lines = []
        res = {}
        while time.time() < start_time + timeout:
            cmds = [
                f'grep "{keyword}" {log_path}',
                "#", "exit"
            ]
            res = run_cmd_in_container(self.nodes[node_index], self.container_name, cmds)
            stdout = res.get("stdout")
            if not stdout:
                continue

            lines = stdout.split("\n")
            lines = lines[1:-3]
            if process_cnt and len(lines) >= process_cnt:
                break

        return lines

    def check_perf_bw_result(self, result_lines, target_bw) -> bool:
        pattern = r'bw:(\d+\.\d+)'

        for line in result_lines:
            match = re.search(pattern, line)
            if match:
                bw = float(match.group(1))
                if bw < target_bw:
                    return False
            else:
                return False
        return True

    def _get_rdma_ipv4(self, node_index=0):
        cmds = [
            "show_gids | grep mlx5 | awk '{print $5}' | grep -E '^([0-9]{1,3}\.){3}[0-9]{1,3}$'",
            "#", "exit"
        ]
        res = run_cmd_in_container(self.nodes[node_index], self.container_name, cmds)
        stdout = res.get("stdout")
        if stdout:
            lines = stdout.split("\n")
            for line in lines:
                if IP_REGEX.fullmatch(line.strip()):
                    return line.strip()
        return '127.0.0.1'