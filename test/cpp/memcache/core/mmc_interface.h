//
// Created by l30026942 on 25-12-9.
//

#ifndef MEMFABRIC_HYBRID_MMC_INTERFACE_H
#define MEMFABRIC_HYBRID_MMC_INTERFACE_H
#include "mmcache_store.h"

static MmcacheStore* GetGlobalMmcacheStore() {
    static MmcacheStore* instance = nullptr;
    static std::once_flag flag;

    std::call_once(flag, []() {
        instance = new MmcacheStore();
        if (!instance) {
            throw std::runtime_error("Failed to create global MmcacheStore instance.");
        }

        int ret = instance->Init(0);
        if (ret != 0) {
            delete instance;
            instance = nullptr;
            throw std::runtime_error("Failed to initialize global MmcacheStore.");
        }
    });

    return instance;
}
#endif //MEMFABRIC_HYBRID_MMC_INTERFACE_H
