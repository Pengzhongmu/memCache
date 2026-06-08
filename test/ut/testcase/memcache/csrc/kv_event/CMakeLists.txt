# 注意：依赖无关的 kv_event 核心测试（test_mmc_kv_event.cpp）已并入 test_mmc_test
# （见 testcase/memcache/csrc/CMakeLists.txt），随默认 UT 套件运行并计入覆盖率。
# 本文件只构建需要 msgpack-cxx 的门控测试，仅在 MMC_ENABLE_KV_EVENTS=ON 时编译。
if (MMC_ENABLE_KV_EVENTS)
    set(kv_event_codec_test_src
            ${CMAKE_CURRENT_SOURCE_DIR}/test_mmc_kv_event_codec.cpp
            ${PROJECT_MMC_SRC_BASE}/csrc/kv_event/mmc_kv_event.cpp
            ${PROJECT_MMC_SRC_BASE}/csrc/kv_event/mmc_kv_event_codec.cpp
    )
    ADD_UNIT_TEST(test_kv_event_codec
            FILES ${kv_event_codec_test_src} ${TEST_SRC_PATHS}/ut_main.cpp
            INCLUDE_PATHS ${TEST_INCLUDE_PATHS} ${MMC_KV_EVENTS_MSGPACK_INCLUDE_DIR}
            LINK_LIBRARIES gtest dl gcov pthread acc_tcp_net_static
            BUILD_FLAGS -fpermissive --coverage -DMSGPACK_NO_BOOST
    )

    # publisher 用 fake transport 测试，不依赖 ZMQ（不编译 zmq transport）。
    set(kv_event_publisher_test_src
            ${CMAKE_CURRENT_SOURCE_DIR}/test_mmc_kv_event_publisher.cpp
            ${PROJECT_MMC_SRC_BASE}/csrc/kv_event/mmc_kv_event.cpp
            ${PROJECT_MMC_SRC_BASE}/csrc/kv_event/mmc_kv_event_codec.cpp
            ${PROJECT_MMC_SRC_BASE}/csrc/kv_event/mmc_kv_event_publisher.cpp
    )
    ADD_UNIT_TEST(test_kv_event_publisher
            FILES ${kv_event_publisher_test_src} ${TEST_SRC_PATHS}/ut_main.cpp
            INCLUDE_PATHS ${TEST_INCLUDE_PATHS} ${MMC_KV_EVENTS_MSGPACK_INCLUDE_DIR}
            LINK_LIBRARIES gtest dl gcov pthread acc_tcp_net_static
            BUILD_FLAGS -fpermissive --coverage -DMSGPACK_NO_BOOST
    )

    set(kv_event_meta_adapter_test_src
            ${CMAKE_CURRENT_SOURCE_DIR}/test_mmc_kv_event_meta_adapter.cpp
            ${PROJECT_MMC_SRC_BASE}/csrc/kv_event/mmc_kv_event.cpp
            ${PROJECT_MMC_SRC_BASE}/csrc/kv_event/mmc_kv_event_codec.cpp
            ${PROJECT_MMC_SRC_BASE}/csrc/kv_event/mmc_kv_event_meta_adapter.cpp
            ${PROJECT_MMC_SRC_BASE}/csrc/kv_event/mmc_kv_event_publisher.cpp
    )
    ADD_UNIT_TEST(test_kv_event_meta_adapter
            FILES ${kv_event_meta_adapter_test_src} ${TEST_SRC_PATHS}/ut_main.cpp
            INCLUDE_PATHS ${TEST_INCLUDE_PATHS} ${MMC_KV_EVENTS_MSGPACK_INCLUDE_DIR}
            LINK_LIBRARIES gtest dl gcov pthread acc_tcp_net_static
            BUILD_FLAGS -fpermissive --coverage -DMSGPACK_NO_BOOST
    )
endif ()
