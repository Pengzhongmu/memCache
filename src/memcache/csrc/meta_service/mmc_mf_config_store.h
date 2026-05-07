/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 */
#ifndef MEM_FABRIC_MMC_MF_CONFIG_STORE_H
#define MEM_FABRIC_MMC_MF_CONFIG_STORE_H

#include <memory>
#include <string>

#include "mmc_common_includes.h"
#include "mf_smem_cs_capi.h"

namespace ock {
namespace mmc {

/**
 * Thin wrapper around mf_cs_store_t (loaded via MFSmemApi / libmf_smem.so).
 * Avoids linking C++ symbols from StoreFactory / ConfigStore.
 */
class MmcMfConfigStore {
public:
    explicit MmcMfConfigStore(mf_cs_store_t *store) : store_(store) {}
    ~MmcMfConfigStore();

    MmcMfConfigStore(const MmcMfConfigStore &) = delete;
    MmcMfConfigStore &operator=(const MmcMfConfigStore &) = delete;

    [[nodiscard]] Result Set(const std::string &key, const std::string &value) noexcept;
    [[nodiscard]] Result Get(const std::string &key, std::string &value, int64_t timeoutMs) noexcept;
    [[nodiscard]] Result Remove(const std::string &key) noexcept;

private:
    mf_cs_store_t *store_;
};

using MmcMfConfigStorePtr = std::shared_ptr<MmcMfConfigStore>;

} // namespace mmc
} // namespace ock

#endif
