/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 */
#include "mmc_mf_config_store.h"

#include <cstring>
#include <vector>

#include "smem_bm_api.h"

namespace ock {
namespace mmc {

MmcMfConfigStore::~MmcMfConfigStore()
{
    if (store_ != nullptr) {
        MFSmemApi::SmemConfigStoreUnref(store_);
        store_ = nullptr;
    }
}

Result MmcMfConfigStore::Set(const std::string &key, const std::string &value) noexcept
{
    return MFSmemApi::SmemConfigStoreSet(store_, key.c_str(), value.c_str());
}

Result MmcMfConfigStore::Get(const std::string &key, std::string &value, int64_t timeoutMs) noexcept
{
    uint32_t len = 0;
    std::vector<char> buf(65536);
    int32_t r = MFSmemApi::SmemConfigStoreGetStr(store_, key.c_str(), buf.data(), static_cast<uint32_t>(buf.size()), &len,
                                           timeoutMs);
    if (r == 0) {
        const size_t cap = buf.empty() ? 0U : buf.size() - 1U;
        const size_t n = (len > 0U && static_cast<size_t>(len) <= cap) ? static_cast<size_t>(len)
                                                                         : strnlen(buf.data(), buf.size());
        value.assign(buf.data(), n);
        return MMC_OK;
    }
    return r;
}

Result MmcMfConfigStore::Remove(const std::string &key) noexcept
{
    return MFSmemApi::SmemConfigStoreRemove(store_, key.c_str());
}

} // namespace mmc
} // namespace ock
