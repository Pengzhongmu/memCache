####################################################################
# Spdlog
####################################################################
add_subdirectory(log)

# memfabric_hybrid 已从 memcache 构建中移除：mf 头文件与 ptracer 实现 vendor 在
# src/memcache/csrc/under_api/；mf 共享库仅在运行时用 dlopen 加载。
