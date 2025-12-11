# 选择合适的基础镜像（根据你的程序架构和系统环境）
# 例如：如果你在 x86_64 上运行 CentOS/RHEL 兼容程序
FROM openeuler-24.03-lts-sp2:latest

# 方法一：直接复制当前目录下所有 .so（不含子目录）
COPY *.so /usr/lib64/

RUN find /tmp/build-context -type f -name "*.so*" -exec cp {} /usr/lib64/ \; \
    && rm -rf /tmp/build-context

# 可选：刷新动态链接缓存（虽然容器中通常不需要）
RUN ldconfig

# 设置默认命令（按需修改）
CMD ["/bin/bash"]