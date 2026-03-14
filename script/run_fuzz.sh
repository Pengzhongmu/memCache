docker run -itd --restart=always --privileged=true --name jch --net=host --entrypoint bash \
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
  8b86d330db14