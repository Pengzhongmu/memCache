
import time

from Lib.MemFabricHybrid.memcache_case_base import MmcCaseBase
from Lib.MemFabricHybrid.global_var import (default_local_service_config, default_meta_service_config,
                                            mf_hybrid_config_dir, mmc_meta_log)


class TC_MEMCACHE_LOCAL_CONF_0028(MmcCaseBase):


    META_CONFIG = f"{mf_hybrid_config_dir}/TC_MEMCACHE_LOCAL_CONF_0028-meta.conf"
    LOCAL_CONFIG = f"{mf_hybrid_config_dir}/TC_MEMCACHE_LOCAL_CONF_0028-local.conf"
    test_port = 10211

    def preTestCase(self):
        self.logStep("P1.系统正常")
        self.stop_metaservice(signal=9)
        time.sleep(2)

        self.logStep("P2.meta service已正常拉起")
        self.generate_new_config(
            src_path=default_meta_service_config,
            dst_path=self.META_CONFIG,
            config_map={
                "ock.mmc.meta_service_url": "tcp://127.0.0.1:5211",
                "ock.mmc.meta_service.config_store_url": "tcp://127.0.0.1:6211"
            }
        )
        self.start_metaservice(config_path=self.META_CONFIG)
        res = self.check_keyword_in_log(mmc_meta_log, "Started MetaService")
        self.assertTrue(res)

    def procedure(self):
        self.logStep("S1.ock.mmc.client.timeout.seconds值为正常值[1, 600]以内的值")
        # self.generate_new_config(
        #     src_path=default_local_service_config,
        #     dst_path=self.LOCAL_CONFIG,
        #     config_map={
        #         "ock.mmc.meta_service_url": "tcp://127.0.0.1:5211",
        #         "ock.mmc.local_service.config_store_url": "tcp://127.0.0.1:6211",
        #         "ock.mmc.local_service.hcom_url": f"tcp://{self.rdma_ip}:7211",
        #         "ock.mmc.client.timeout.seconds": "333"
        #     }
        # )

        self.logStep("E1.操作成功")

        self.logStep("S2.拉起local service进程")
        local_log = self.start_test_server(config_path=self.LOCAL_CONFIG, port=self.test_port)
        client = self.get_test_client(port=self.test_port)

        ret = client.set_local_config("meta_service_url", "tcp://127.0.0.1:5211")
        self.assertEqual(ret, 0)
        client.set_local_config("config_store_url", "tcp://127.0.0.1:6211")
        client.set_local_config("hcom_url", f"tcp://{self.rdma_ip}:7211")
        client.set_local_config("client_timeout_seconds", 333)

        client.local_config_str()
        ret = client.setup_mmc()
        self.assertEqual(ret, 0)

        res = client.init_mmc()
        self.assertEqual(res, 0)
        res = self.check_keyword_in_log(local_log, "Started LocalService")
        self.assertTrue(res)

        res = client.close_mmc()
        self.assertEqual(res, 0)
        self.logStep("E2.进程拉起成功，日志中打印正常")
        res = self.check_keyword_in_log(local_log, "MetaNetClient stopped")
        self.assertTrue(res)

    def postTestCase(self):
        self.stop_test_server(signal=9)
        self.stop_metaservice()
