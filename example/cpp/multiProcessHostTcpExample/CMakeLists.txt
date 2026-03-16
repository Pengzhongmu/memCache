set(MULTI_PROCESS_HOST_TCP_TARGET memcache_host_tcp_multi_process_test)

set(CMAKE_SKIP_RPATH FALSE)
# 递归查找所有头文件目录
file(GLOB_RECURSE ALL_HEADERS
        "${PROJECT_SOURCE_DIR}/src/memcache/include/*.h"
)

set(INCLUDE_DIRS "")
foreach (header ${ALL_HEADERS})
    # 获取头文件所在目录
    get_filename_component(HEADER_DIR ${header} PATH)
    list(APPEND INCLUDE_DIRS ${HEADER_DIR})
endforeach ()

# 去重包含目录
list(REMOVE_DUPLICATES INCLUDE_DIRS)

# 添加包含目录
include_directories(${INCLUDE_DIRS})

list(LENGTH INCLUDE_DIRS INCLUDE_DIRS_COUNT)
message(STATUS "Project configured with ${INCLUDE_DIRS_COUNT} include directories")

# 创建可执行文件
add_executable(${MULTI_PROCESS_HOST_TCP_TARGET}
        multi_process_host_tcp_example.cpp)
target_link_libraries(${MULTI_PROCESS_HOST_TCP_TARGET} PUBLIC mmc_shared)
# 查找 Python 开发库
find_package(Python3 REQUIRED COMPONENTS Development)
target_link_libraries(${MULTI_PROCESS_HOST_TCP_TARGET} PUBLIC
        Python3::Python  # 添加 Python 库
        pthread
        dl
)
install(TARGETS ${MULTI_PROCESS_HOST_TCP_TARGET}
        RUNTIME DESTINATION ${TARGET_INSTALL_DIR}/memcache/bin
        PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
