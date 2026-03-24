set(CLUSTER_RESILIENCE_TARGET memcache_cluster_resilience_test)

set(CMAKE_SKIP_RPATH FALSE)

# 创建可执行文件
add_executable(${CLUSTER_RESILIENCE_TARGET}
        cluster_resilience_example.cpp)
target_include_directories(${CLUSTER_RESILIENCE_TARGET} PRIVATE
        ${PROJECT_SOURCE_DIR}/src/memcache/include
        ${PROJECT_SOURCE_DIR}/src/memcache/include/cpp
)
target_link_libraries(${CLUSTER_RESILIENCE_TARGET} PUBLIC mmc_shared)
find_package(Python3 REQUIRED COMPONENTS Development)
target_link_libraries(${CLUSTER_RESILIENCE_TARGET} PUBLIC
        Python3::Python
        pthread
        dl
)
install(TARGETS ${CLUSTER_RESILIENCE_TARGET}
        RUNTIME DESTINATION ${TARGET_INSTALL_DIR}/memcache/bin
        PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
