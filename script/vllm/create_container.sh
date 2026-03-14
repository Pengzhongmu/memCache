docker run --name indirect_B150 -it -d --net=host --shm-size=500g \
--privileged=true \
-w /home \
--device=/dev/davinci_manager \
--device=/dev/hisi_hdc \
--device=/dev/devmm_svm \
--entrypoint=bash \
-v /mnt:/mnt \
-v /data:/data \
-v /dev:/dev \
-v /dev/nvme1n1p2:/dev/nvme1n1p2 \
-v /usr/local/Ascend/driver:/usr/local/Ascend/driver \
-v /usr/local/dcmi:/usr/local/dcmi \
-v /usr/local/bin/npu-smi:/usr/local/bin/npu-smi \
-v /usr/local/sbin:/usr/local/sbin \
-v /home:/home \
-v /tmp:/tmp \
-v /usr/share/zoneinfo/Asia/Shanghai:/etc/localtime \
vllm-ascend:dev-2.3.RC1.B150-800I-A2-py311-Ubuntu24.04-lts-aarch64