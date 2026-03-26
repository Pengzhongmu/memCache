
  全部在仓库根目录 /root/memcache 执行：

  cd /root/memcache

  mkdir -p src/memcache/python/memcache_hybrid/lib
  mkdir -p 3rdparty/memfabric_hybrid/src/smem/python/memfabric_hybrid/memfabric_hybrid/lib

  ln -sf /root/memcache/cmake-build-debug/src/memcache/csrc/python_wrapper/_pymmc.cpython-312-x86_64-linux-
  gnu.so \
    /root/memcache/src/memcache/python/memcache_hybrid/_pymmc.cpython-312-x86_64-linux-gnu.so

  ln -sf /root/memcache/cmake-build-debug/src/memcache/csrc/libmf_memcache.so \
    /root/memcache/src/memcache/python/memcache_hybrid/lib/libmf_memcache.so

  ln -sf /root/memcache/cmake-build-debug/3rdparty/memfabric_hybrid/src/smem/csrc/python_wrapper/
  memfabric_hybrid/_pymf_hybrid.cpython-312-x86_64-linux-gnu.so \
    /root/memcache/3rdparty/memfabric_hybrid/src/smem/python/memfabric_hybrid/memfabric_hybrid/
  _pymf_hybrid.cpython-312-x86_64-linux-gnu.so

  ln -sf /root/memcache/cmake-build-debug/3rdparty/memfabric_hybrid/src/smem/csrc/python_wrapper/
  mk_transfer_adapter/_pymf_transfer.cpython-312-x86_64-linux-gnu.so \
    /root/memcache/3rdparty/memfabric_hybrid/src/smem/python/memfabric_hybrid/memfabric_hybrid/
  _pymf_transfer.cpython-312-x86_64-linux-gnu.so

  ln -sf /root/memcache/cmake-build-debug/3rdparty/memfabric_hybrid/src/hybm/csrc/libmf_hybm_core.so \
    /root/memcache/3rdparty/memfabric_hybrid/src/smem/python/memfabric_hybrid/memfabric_hybrid/lib/
  libmf_hybm_core.so

  ln -sf /root/memcache/cmake-build-debug/3rdparty/memfabric_hybrid/src/smem/csrc/libmf_smem.so \
    /root/memcache/3rdparty/memfabric_hybrid/src/smem/python/memfabric_hybrid/memfabric_hybrid/lib/
  libmf_smem.so

  然后准备配置并启动：

  cd /root/memcache

  mkdir -p /tmp/config
  cp config/mmc-local.conf /tmp/config/mmc-local.conf
  cp config/mmc-meta.conf /tmp/config/mmc-meta.conf

  sed -i 's/ock.mmc.local_service.protocol = host_rdma/ock.mmc.local_service.protocol = host_tcp/' /tmp/config/
  mmc-local.conf
  sed -i 's/ock.mmc.local_service.dram.size = 1GB/ock.mmc.local_service.dram.size = 32MB/' /tmp/config/mmc-
  local.conf

  export PYTHONPATH=/root/memcache/src/memcache/python:/root/memcache/3rdparty/memfabric_hybrid/src/smem/
  python/memfabric_hybrid
  export LD_LIBRARY_PATH=/root/memcache/cmake-build-debug/src/memcache/csrc:/root/memcache/cmake-build-
  debug/3rdparty/memfabric_hybrid/src/hybm/csrc:/root/memcache/cmake-build-debug/3rdparty/memfabric_hybrid/src/
  smem/csrc:${LD_LIBRARY_PATH}
  export MMC_META_CONFIG_PATH=/tmp/config/mmc-meta.conf
  export MMC_LOCAL_CONFIG_PATH=/tmp/config/mmc-local.conf

  pkill -9 -x mmc_meta_service 2>/dev/null || true
  /root/memcache/cmake-build-debug/src/memcache/csrc/daemon/mmc_meta_service &

  最后直接跑脚本：

  cd /root/memcache
  python3 example/python/clusterResilienceExample.py 4 0 3 10 full