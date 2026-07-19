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
#ifndef MEM_FABRIC_MOCK_SMEM_BM_CAPTURE_H
#define MEM_FABRIC_MOCK_SMEM_BM_CAPTURE_H

#include <cstdlib>
#include <dlfcn.h>
#include <string>

#include "smem_bm.h"

namespace ock {
namespace mmc {
namespace test {
using MockGetLastCreate2OptionFn = const smem_bm_create_option_t *(*)();
using MockResetLastCreate2OptionFn = void (*)();

inline void *GetMockSmemLibHandle()
{
    static void *handle = []() -> void * {
        const char *libDir = std::getenv("MEMFABRIC_HYBRID_EXTEND_LIB_PATH");
        if (libDir == nullptr || libDir[0] == '\0') {
            return nullptr;
        }
        std::string libPath = libDir;
        if (libPath.back() != '/') {
            libPath.push_back('/');
        }
        libPath.append("libmf_smem.so");
        return dlopen(libPath.c_str(), RTLD_LAZY);
    }();
    return handle;
}

inline const smem_bm_create_option_t *GetLastCreate2Option()
{
    void *handle = GetMockSmemLibHandle();
    if (handle == nullptr) {
        return nullptr;
    }
    auto fn = reinterpret_cast<MockGetLastCreate2OptionFn>(dlsym(handle, "MockSmemBmGetLastCreate2Option"));
    return fn != nullptr ? fn() : nullptr;
}

inline bool IsCreate2CaptureAvailable()
{
    void *handle = GetMockSmemLibHandle();
    if (handle == nullptr) {
        return false;
    }
    return dlsym(handle, "MockSmemBmGetLastCreate2Option") != nullptr &&
           dlsym(handle, "MockSmemBmResetLastCreate2Option") != nullptr;
}

inline void ResetLastCreate2Option()
{
    void *handle = GetMockSmemLibHandle();
    if (handle == nullptr) {
        return;
    }
    auto fn = reinterpret_cast<MockResetLastCreate2OptionFn>(dlsym(handle, "MockSmemBmResetLastCreate2Option"));
    if (fn != nullptr) {
        fn();
    }
}
} // namespace test
} // namespace mmc
} // namespace ock

#endif // MEM_FABRIC_MOCK_SMEM_BM_CAPTURE_H
