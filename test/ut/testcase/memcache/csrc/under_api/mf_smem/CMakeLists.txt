# Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
# MemCache_Hybrid is licensed under Mulan PSL v2.
# You can use this software according to the terms and conditions of the Mulan PSL v2.
# You may obtain a copy of Mulan PSL v2 at:
#          http://license.coscl.org.cn/MulanPSL2
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
# EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
# MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
# See the Mulan PSL v2 for more details.

file(GLOB_RECURSE mf_smem_src
        ${CMAKE_CURRENT_SOURCE_DIR}/mf_smem_api_test.cpp
)
ADD_UNIT_TEST(test_mf_smem_api
        FILES ${mf_smem_src} ${TEST_SRC_PATHS}/ut_main.cpp
        INCLUDE_PATHS ${TEST_INCLUDE_PATHS}
        LINK_LIBRARIES ${TEST_DEPEND_LIBS}
        BUILD_FLAGS -fpermissive --coverage -DMOCK_MF_SMEM_LIB_DIR="${PROJECT_OUTPUT_PATH}/test/mock_mf_smem/lib64"
)
add_dependencies(test_mf_smem_api mock_mf_smem)
set_tests_properties(test_mf_smem_api PROPERTIES
        ENVIRONMENT "LD_LIBRARY_PATH=${PROJECT_OUTPUT_PATH}/test/mock_mf_smem/lib64:$ENV{LD_LIBRARY_PATH}"
)