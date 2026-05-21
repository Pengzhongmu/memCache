# Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
# MemCache_Hybrid is licensed under Mulan PSL v2.

ADD_UNIT_TEST(test_mf_smem_api
        FILES
        ${CMAKE_CURRENT_SOURCE_DIR}/mf_smem_api_test.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../meta_service/mock_smem.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../meta_service/mock_smem_bm.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../meta_service/mock_mf_acc.cpp
        ${TEST_SRC_PATHS}/ut_main.cpp
        INCLUDE_PATHS ${TEST_INCLUDE_PATHS}
        LINK_LIBRARIES ${TEST_DEPEND_LIBS}
        BUILD_FLAGS -fpermissive --coverage
)
