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





docker run -itd --restart=always --privileged=true --name jch --net=host --shm-size=500g --entrypoint bash \
  -v /home:/home \
  -v /mnt/share:/mnt/share \
--device=/dev/davinci0:/dev/davinci0 \
--device=/dev/davinci_manager:/dev/davinci_manager \
--device=/dev/devmm_svm:/dev/devmm_svm \
--device=/dev/hisi_hdc:/dev/hisi_hdc \
-v /usr/local/dcmi:/usr/local/dcmi:ro \
-v /usr/local/sbin/npu-smi:/usr/local/sbin/npu-smi:ro \
-v /usr/local/Ascend/driver/lib64/common:/usr/local/Ascend/driver/lib64/common:ro \
-v /usr/local/Ascend/driver/lib64/driver:/usr/local/Ascend/driver/lib64/driver:ro \
-v /etc/ascend_install.info:/etc/ascend_install.info:ro \
-v /etc/vnpu.cfg:/etc/vnpu.cfg:ro \
-v /usr/local/Ascend/driver/version.info:/usr/local/Ascend/driver/version.info:ro \
-v /var/queue_schedule:/var/queue_schedule:ro \
  quay.io/ascend/vllm-ascend:glm5-a3