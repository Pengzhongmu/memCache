docker run -itd --privileged=true --name jch2 --net=host --entrypoint bash \
--device=/dev/uburma/bonding_dev_0 \
--device=/dev/uburma/udma2 \
--device=/dev/uburma/udma3 \
--device=/dev/uburma/udma4 \
--device=/dev/uburma/udma5 \
--device=/dev/uburma/udma6 \
--device=/dev/uburma/udma7 \
--device=/dev/ummu/tid \
-v /home:/home \
-v /usr/lib64:/usr/lib64:ro \
-v /usr/lib:/usr/lib:ro \
-v /usr/bin:/usr/bin:ro \
-v /sys/class/ubcore:/sys/class/ubcore:delegated \
-v /sys/devices/ub_bus_controller0:/sys/devices/ub_bus_controller0:delegated \
-v /sys/devices/ub_bus_controller1:/sys/devices/ub_bus_controller1:delegated \
-v /sys/devices/system/cpu/online:/sys/devices/system/cpu/online:delegated \
-v /sys/devices/virtual/ubcore:/sys/devices/virtual/ubcore:delegated \
-v /etc/localtime:/etc/localtime:delegated \
openeuler-24.03-ub:lastest


  zstd -dc py311_ubuntu22_sshd.tar.zst | docker load


export MMC_META_CONFIG_PATH=/usr/local/mxc/memfabric_hybrid/latest/config/mmc-meta.conf;
export MMC_LOCAL_CONFIG_PATH=/usr/local/mxc/memfabric_hybrid/latest/config/mmc-local.conf;
source /usr/local/mxc/memfabric_hybrid/set_env.sh

export MMC_META_CONFIG_PATH=/root/config/mmc-meta.conf;
export MMC_LOCAL_CONFIG_PATH=/root/config/mmc-local.conf;



mkdir -p ./libs && \
cp \
  /root/libboundscheck.so \
  /root/libhcom.so \
  /usr/lib64/libc.so.6 \
  /usr/lib64/libdl.so.2 \
  /usr/lib64/libgcc_s.so.1 \
  /usr/lib64/libm.so.6 \
  /usr/lib64/libpthread.so.0 \
  /usr/lib64/libpython3.11.so.1.0 \
  /usr/lib64/librt.so.1 \
  /usr/lib64/libstdc++.so.6 \
  /usr/lib64/libummu.so \
  /usr/lib64/liburma_common.so.0 \
  /usr/lib64/liburma.so.0 \
  /usr/lib64/urma/liburma_ubagg.so.0.0.1 \
  /usr/lib64/urma/liburma-udma.so \
  ./libs/