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
#ifndef MEM_FABRIC_MMC_DFC_PROXY_H
#define MEM_FABRIC_MMC_DFC_PROXY_H

#include <mutex>
#include <map>
#include <vector>
#include <string>
#include "mmc_def.h"
#include "mmc_types.h"
#include "mmc_ref.h"

namespace ock {
namespace mmc {

class MmcDfcProxy : public MmcReferable {
public:
    explicit MmcDfcProxy(const std::string &name) : name_(name) {}
    ~MmcDfcProxy() override = default;

    // 删除拷贝构造函数和赋值运算符
    MmcDfcProxy(const MmcDfcProxy&) = delete;
    MmcDfcProxy& operator=(const MmcDfcProxy&) = delete;

    Result InitDfc(const char *path);
    void DestroyDfc();
    Result Put(const std::string &key, void *buf, size_t length);
    Result Get(const std::string &key, void *buf, size_t length);
    Result Exist(const std::string &key);
    Result Delete(const std::string &key);
    Result GetLength(const std::string &key, size_t &length);
    Result BatchPut(const std::vector<std::string> &keys, const std::vector<void *> &bufs,
        const std::vector<size_t> &lengths, std::vector<int> &results);
    Result BatchGet(const std::vector<std::string> &keys, void **bufs,
        std::vector<size_t> &lengths, std::vector<int> &results);
    Result BatchExist(const std::vector<std::string> &keys, bool *results);
    Result BatchDelete(const std::vector<std::string> &keys, std::vector<int32_t> &results);
    Result BatchGetLength(const std::vector<std::string> &keys, std::vector<size_t> &lengths,
        std::vector<int32_t> &results);
    Result BatchGetFree(void **bufs, int keysCount);

private:
    std::string name_;
    bool started_ = false;
    std::mutex mutex_;
};

using MmcDfcProxyPtr = MmcRef<MmcDfcProxy>;

class MmcDfcProxyFactory : public MmcReferable {
public:
    static MmcDfcProxyPtr GetInstance(const std::string& key = "")
    {
        std::lock_guard<std::mutex> lock(instanceMutex_);
        const auto it = instances_.find(key);
        if (it == instances_.end()) {
            MmcRef<MmcDfcProxy> instance = new (std::nothrow)MmcDfcProxy("dfcProxy");
            if (instance == nullptr) {
                MMC_LOG_ERROR("new object failed, probably out of memory");
                return nullptr;
            }
            instances_[key] = instance;
            return instance;
        }
        return it->second;
    }

private:
    static std::map<std::string, MmcRef<MmcDfcProxy>> instances_;
    static std::mutex instanceMutex_;
};
}
}

#endif  // MEM_FABRIC_MMC_DFC_PROXY_H
