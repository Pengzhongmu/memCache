set(MULTI_PROCESS_HOST_TCP_TARGET memcache_host_tcp_multi_process_test)

add_executable(${MULTI_PROCESS_HOST_TCP_TARGET}
        multi_process_host_tcp_example.cpp)
target_link_libraries(${MULTI_PROCESS_HOST_TCP_TARGET} PUBLIC memcache_example_common)

if (BUILD_CPP_EXAMPLE)
    install(TARGETS ${MULTI_PROCESS_HOST_TCP_TARGET}
            RUNTIME DESTINATION ${TARGET_INSTALL_DIR}/memcache/bin
            PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
endif ()
