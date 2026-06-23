/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
*/
#include <gtest/gtest.h>
#include <cstdlib>
#include <cstring>
#include <string>

int main(int argc, char *argv[])
{
#ifdef MOCK_MF_SMEM_LIB_DIR
    const char *existing = getenv("LD_LIBRARY_PATH");
    std::string newPath = MOCK_MF_SMEM_LIB_DIR;
    if (existing != nullptr && strlen(existing) > 0) {
        newPath += std::string(":") + existing;
    }
    setenv("LD_LIBRARY_PATH", newPath.c_str(), 1);
#endif
    testing::InitGoogleTest(&argc, argv);
    int ret = RUN_ALL_TESTS();
    return ret;
}