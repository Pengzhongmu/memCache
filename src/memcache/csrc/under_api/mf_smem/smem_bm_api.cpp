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
#include <dlfcn.h>
#include "smem_bm_api.h"
#include "mmc_functions.h"

namespace ock {
namespace mmc {

bool MFSmemApi::gLoaded = false;
bool MFSmemApi::gTransitionalMode = false;
std::mutex MFSmemApi::gMutex;
void *MFSmemApi::gSmemHandle = nullptr;
const char *MFSmemApi::gSmemLibName = "libmf_smem.so";

smemInitFunc MFSmemApi::gSmemInit = nullptr;
smemUnInitFunc MFSmemApi::gSmemUnInit = nullptr;
smemSetExternLoggerFunc MFSmemApi::gSmemSetExternLogger = nullptr;
smemSetLogLevelFunc MFSmemApi::gSmemSetLogLevel = nullptr;
smemGetLastErrMsgFunc MFSmemApi::gSemGetLastErrMsg = nullptr;
smemGetAndClearLastErrMsgFunc MFSmemApi::gSmemGetAndClearLastErrMsg = nullptr;

smemBmConfigInitFunc MFSmemApi::gSmemBmConfigInit = nullptr;
smemBmInitFunc MFSmemApi::gSmemBmInit = nullptr;
smemBmUnInitFunc MFSmemApi::gSmemBmUnInit = nullptr;
smemBmGetRankIdFunc MFSmemApi::gSmemBmGetRankId = nullptr;
smemBmCreate2Func MFSmemApi::gSmemBmCreate2 = nullptr;
smemBmDestroyFunc MFSmemApi::gSmemBmDestroy = nullptr;
smemBmJoinFunc MFSmemApi::gSmemBmJoin = nullptr;
smemBmPtrByMemTypeFunc MFSmemApi::gSmemBmPtrByMemType = nullptr;
smemBmGetLocalMemSizeByMemTypeFunc MFSmemApi::gSmemBmGetLocalMemSizeByMemType = nullptr;
smemBmCopyFunc MFSmemApi::gSmemBmCopy = nullptr;
smemBmCopyBatchFunc MFSmemApi::gSmemBmCopyBatch = nullptr;
smemBmRegisterUserMemFunc MFSmemApi::gSmemBmRegisterUserMem = nullptr;
smemBmUnregisterUserMemFunc MFSmemApi::gSmemBmUnregisterUserMem = nullptr;
smemBmWaitFunc MFSmemApi::gSmemBmWait = nullptr;

Result MFSmemApi::LoadAllSymbols()
{
#define LOAD_SMEM_SYM(field, name) \
    if (LoadSymbol(name, reinterpret_cast<void **>(&field)) != MMC_OK) { \
        return MMC_ERROR; \
    }

    LOAD_SMEM_SYM(gSmemInit, "smem_init");
    LOAD_SMEM_SYM(gSmemUnInit, "smem_uninit");
    LOAD_SMEM_SYM(gSmemSetExternLogger, "smem_set_extern_logger");
    LOAD_SMEM_SYM(gSmemSetLogLevel, "smem_set_log_level");
    LOAD_SMEM_SYM(gSemGetLastErrMsg, "smem_get_last_err_msg");
    LOAD_SMEM_SYM(gSmemGetAndClearLastErrMsg, "smem_get_and_clear_last_err_msg");

    LOAD_SMEM_SYM(gSmemBmConfigInit, "smem_bm_config_init");
    LOAD_SMEM_SYM(gSmemBmInit, "smem_bm_init");
    LOAD_SMEM_SYM(gSmemBmUnInit, "smem_bm_uninit");
    LOAD_SMEM_SYM(gSmemBmGetRankId, "smem_bm_get_rank_id");
    LOAD_SMEM_SYM(gSmemBmCreate2, "smem_bm_create2");
    LOAD_SMEM_SYM(gSmemBmDestroy, "smem_bm_destroy");
    LOAD_SMEM_SYM(gSmemBmJoin, "smem_bm_join");
    LOAD_SMEM_SYM(gSmemBmPtrByMemType, "smem_bm_ptr_by_mem_type");
    LOAD_SMEM_SYM(gSmemBmGetLocalMemSizeByMemType, "smem_bm_get_local_mem_size_by_mem_type");
    LOAD_SMEM_SYM(gSmemBmCopy, "smem_bm_copy");
    LOAD_SMEM_SYM(gSmemBmCopyBatch, "smem_bm_copy_batch");
    LOAD_SMEM_SYM(gSmemBmRegisterUserMem, "smem_bm_register_user_mem");
    LOAD_SMEM_SYM(gSmemBmUnregisterUserMem, "smem_bm_unregister_user_mem");
    LOAD_SMEM_SYM(gSmemBmWait, "smem_bm_wait");

#undef LOAD_SMEM_SYM
    return MMC_OK;
}

Result MFSmemApi::LoadSymbol(const char *symbolName, void **target)
{
    dlerror();
    void *sym = dlsym(gSmemHandle, symbolName);
    const char *err = dlerror();
    if (sym == nullptr) {
        MMC_LOG_ERROR("Failed to dlsym " << symbolName << ", error: " << (err != nullptr ? err : "unknown"));
        return MMC_ERROR;
    }
    *target = sym;
    return MMC_OK;
}

void *MFSmemApi::OpenTransitionalHandle()
{
    Dl_info info{};
    if (dladdr(reinterpret_cast<void *>(&LoadAllSymbols), &info) != 0 && info.dli_fname != nullptr) {
        void *handle = dlopen(info.dli_fname, RTLD_LAZY | RTLD_NOLOAD);
        if (handle != nullptr) {
            return handle;
        }
        handle = dlopen(info.dli_fname, RTLD_LAZY);
        if (handle != nullptr) {
            return handle;
        }
    }
    return dlopen(nullptr, RTLD_LAZY | RTLD_GLOBAL);
}

Result MFSmemApi::LoadLibrary(const std::string &libDirPath)
{
    MMC_LOG_DEBUG("try to load smem symbols, lib: " << gSmemLibName << ", dir: " << libDirPath);
    std::lock_guard<std::mutex> guard(gMutex);
    if (gLoaded) {
        return MMC_OK;
    }

    gTransitionalMode = libDirPath.empty();
    if (gTransitionalMode) {
        // Phase 1: symbols come from statically linked smem or UT mocks in the main binary.
        gSmemHandle = OpenTransitionalHandle();
        if (gSmemHandle == nullptr) {
            MMC_LOG_ERROR("open transitional smem handle failed, error: " << dlerror());
            return MMC_ERROR;
        }
    } else {
        std::string realPath;
        auto ret = Func::LibraryRealPath(libDirPath, std::string(gSmemLibName), realPath);
        if (ret != MMC_OK) {
            MMC_LOG_ERROR(libDirPath << " get lib path failed, ret: " << ret);
            return ret;
        }

        gSmemHandle = dlopen(realPath.c_str(), RTLD_NOW);
        if (gSmemHandle == nullptr) {
            MMC_LOG_ERROR("open library failed, path: " << realPath << ", error: " << dlerror());
            return MMC_ERROR;
        }
    }

    if (LoadAllSymbols() != MMC_OK) {
        if (!gTransitionalMode) {
            dlclose(gSmemHandle);
        }
        gSmemHandle = nullptr;
        return MMC_ERROR;
    }

    gLoaded = true;
    return MMC_OK;
}
} // namespace mmc
} // namespace ock
