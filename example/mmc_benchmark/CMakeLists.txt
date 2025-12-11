
# 创建可执行文件
add_executable(mmc_bench gen.cpp mmc_benchmark.cpp perf.cpp)
target_link_libraries(mmc_bench PUBLIC mmc_shared)
# 查找 Python 开发库
find_package(Python3 REQUIRED COMPONENTS Development)
target_link_libraries(mmc_bench PUBLIC
        Python3::Python  # 添加 Python 库
        pthread
        dl
)

# 设置目标属性
target_include_directories(mmc_bench PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(mmc_bench PUBLIC ${PROJECT_SOURCE_DIR}/src/memcache/include)
target_include_directories(mmc_bench PUBLIC ${PROJECT_SOURCE_DIR}/src/memcache/include/cpp)
target_include_directories(mmc_bench PUBLIC ${PROJECT_SOURCE_DIR}/src/memcache/csrc)
target_include_directories(mmc_bench PUBLIC ${PROJECT_SOURCE_DIR}/src/memcache/csrc/common)
target_include_directories(mmc_bench PUBLIC ${PROJECT_SOURCE_DIR}/src/memcache/csrc/client)
target_include_directories(mmc_bench PUBLIC ${PROJECT_SOURCE_DIR}/src/memcache/csrc/log)

target_compile_options(mmc_bench PRIVATE -W)

install(TARGETS mmc_bench
        RUNTIME DESTINATION ${TARGET_INSTALL_DIR}/memcache/bin
        PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)