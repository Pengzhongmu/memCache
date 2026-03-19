set(MULTI_PROCESS_HOST_TCP_TARGET memcache_host_tcp_multi_process_test)

set(CMAKE_SKIP_RPATH FALSE)

# 创建可执行文件
add_executable(${MULTI_PROCESS_HOST_TCP_TARGET}
        multi_process_host_tcp_example.cpp)
target_include_directories(${MULTI_PROCESS_HOST_TCP_TARGET} PRIVATE
        ${PROJECT_SOURCE_DIR}/src/memcache/include
        ${PROJECT_SOURCE_DIR}/src/memcache/include/cpp
)
target_link_libraries(${MULTI_PROCESS_HOST_TCP_TARGET} PUBLIC mmc_shared)
find_package(Python3 REQUIRED COMPONENTS Development)
target_link_libraries(${MULTI_PROCESS_HOST_TCP_TARGET} PUBLIC
        Python3::Python
        pthread
        dl
)
install(TARGETS ${MULTI_PROCESS_HOST_TCP_TARGET}
        RUNTIME DESTINATION ${TARGET_INSTALL_DIR}/memcache/bin
        PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
