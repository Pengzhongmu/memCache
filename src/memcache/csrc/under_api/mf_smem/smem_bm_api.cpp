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
#include <cstdlib>
#include <dlfcn.h>
#include "smem_bm_api.h"

namespace ock {
namespace mmc {

bool MFSmemApi::gLoaded = false;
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
smemBmCreateFunc MFSmemApi::gSmemBmCreate = nullptr;
smemBmCreate2Func MFSmemApi::gSmemBmCreate2 = nullptr;
smemBmDestroyFunc MFSmemApi::gSmemBmDestroy = nullptr;
smemBmJoinFunc MFSmemApi::gSmemBmJoin = nullptr;
smemBmLeaveFunc MFSmemApi::gSmemBmLeave = nullptr;
smemBmPtrFunc MFSmemApi::gSmemBmPtr = nullptr;
smemBmPtrByMemTypeFunc MFSmemApi::gSmemBmPtrByMemType = nullptr;
smemBmGetLocalMemSizeByMemTypeFunc MFSmemApi::gSmemBmGetLocalMemSizeByMemType = nullptr;
smemBmCopyParamsFunc MFSmemApi::gSmemBmCopyParams = nullptr;
smemBmCopyBatchFunc MFSmemApi::gSmemBmCopyBatch = nullptr;
smemBmRegisterUserMemFunc MFSmemApi::gSmemBmRegisterUserMem = nullptr;
smemBmUnregisterUserMemFunc MFSmemApi::gSmemBmUnregisterUserMem = nullptr;
smemBmWaitFunc MFSmemApi::gSmemBmWait = nullptr;

mfCsFactorySetTlsFunc MFSmemApi::gMfCsFactorySetTls = nullptr;
mfCsFactoryCreateFunc MFSmemApi::gMfCsFactoryCreate = nullptr;
mfCsFactoryDestroyFunc MFSmemApi::gMfCsFactoryDestroy = nullptr;
mfCsStoreUnrefFunc MFSmemApi::gMfCsStoreUnref = nullptr;
mfCsStoreSetFunc MFSmemApi::gMfCsStoreSet = nullptr;
mfCsStoreGetStrFunc MFSmemApi::gMfCsStoreGetStr = nullptr;
mfCsStoreRemoveFunc MFSmemApi::gMfCsStoreRemove = nullptr;

void MFSmemApi::SmemBmUninit(uint32_t flags)
{
    if (gSmemBmUnInit != nullptr) {
        gSmemBmUnInit(flags);
    }
}

Result MFSmemApi::LoadLibrary(const std::string &libDirPath)
{
    MMC_LOG_DEBUG("try to load library: " << gSmemLibName << ", dir: " << libDirPath);
    std::lock_guard<std::mutex> guard(gMutex);
    if (gLoaded) {
        return MMC_OK;
    }

    std::string realPath;
#ifdef UT_ENABLED
    (void)libDirPath;
    gSmemHandle = dlopen(nullptr, RTLD_NOW);
#else
    if (!libDirPath.empty()) {
        auto ret = Func::LibraryRealPath(libDirPath, std::string(gSmemLibName), realPath);
        if (ret != MMC_OK) {
            MMC_LOG_ERROR(libDirPath << "get lib path failed, ret: " << ret);
            return MMC_ERROR;
        }
    } else {
        const char *envDir = std::getenv("MMC_MF_LIB_DIR");
        if (envDir != nullptr && envDir[0] != '\0') {
            auto ret = Func::LibraryRealPath(std::string(envDir), std::string(gSmemLibName), realPath);
            if (ret != MMC_OK) {
                MMC_LOG_ERROR("MMC_MF_LIB_DIR get lib path failed, ret: " << ret);
                return MMC_ERROR;
            }
        } else {
            realPath = std::string(gSmemLibName);
        }
    }
    gSmemHandle = dlopen(realPath.c_str(), RTLD_NOW);
#endif
    if (gSmemHandle == nullptr) {
        MMC_LOG_ERROR("open library failed, path: " << realPath << ", error: " << dlerror());
        return MMC_ERROR;
    }

    DL_LOAD_SYM(gSmemInit, smemInitFunc, gSmemHandle, "smem_init");
    DL_LOAD_SYM(gSmemUnInit, smemUnInitFunc, gSmemHandle, "smem_uninit");
    DL_LOAD_SYM(gSmemSetExternLogger, smemSetExternLoggerFunc, gSmemHandle, "smem_set_extern_logger");
    DL_LOAD_SYM(gSmemSetLogLevel, smemSetLogLevelFunc, gSmemHandle, "smem_set_log_level");
    DL_LOAD_SYM(gSemGetLastErrMsg, smemGetLastErrMsgFunc, gSmemHandle, "smem_get_last_err_msg");
    DL_LOAD_SYM(gSmemGetAndClearLastErrMsg, smemGetAndClearLastErrMsgFunc, gSmemHandle, "smem_get_and_clear_last_err_msg");

    DL_LOAD_SYM(gSmemBmConfigInit, smemBmConfigInitFunc, gSmemHandle, "smem_bm_config_init");
    DL_LOAD_SYM(gSmemBmInit, smemBmInitFunc, gSmemHandle, "smem_bm_init");
    DL_LOAD_SYM(gSmemBmUnInit, smemBmUnInitFunc, gSmemHandle, "smem_bm_uninit");
    DL_LOAD_SYM(gSmemBmGetRankId, smemBmGetRankIdFunc, gSmemHandle, "smem_bm_get_rank_id");
    DL_LOAD_SYM(gSmemBmCreate, smemBmCreateFunc, gSmemHandle, "smem_bm_create");
    DL_LOAD_SYM(gSmemBmCreate2, smemBmCreate2Func, gSmemHandle, "smem_bm_create2");
    DL_LOAD_SYM(gSmemBmDestroy, smemBmDestroyFunc, gSmemHandle, "smem_bm_destroy");
    DL_LOAD_SYM(gSmemBmJoin, smemBmJoinFunc, gSmemHandle, "smem_bm_join");
    DL_LOAD_SYM(gSmemBmLeave, smemBmLeaveFunc, gSmemHandle, "smem_bm_leave");
    DL_LOAD_SYM(gSmemBmPtr, smemBmPtrFunc, gSmemHandle, "smem_bm_ptr");
    DL_LOAD_SYM(gSmemBmPtrByMemType, smemBmPtrByMemTypeFunc, gSmemHandle, "smem_bm_ptr_by_mem_type");
    DL_LOAD_SYM(gSmemBmGetLocalMemSizeByMemType, smemBmGetLocalMemSizeByMemTypeFunc, gSmemHandle,
                "smem_bm_get_local_mem_size_by_mem_type");
    DL_LOAD_SYM(gSmemBmCopyParams, smemBmCopyParamsFunc, gSmemHandle, "smem_bm_copy");
    DL_LOAD_SYM(gSmemBmCopyBatch, smemBmCopyBatchFunc, gSmemHandle, "smem_bm_copy_batch");
    DL_LOAD_SYM(gSmemBmRegisterUserMem, smemBmRegisterUserMemFunc, gSmemHandle, "smem_bm_register_user_mem");
    DL_LOAD_SYM(gSmemBmUnregisterUserMem, smemBmUnregisterUserMemFunc, gSmemHandle, "smem_bm_unregister_user_mem");
    DL_LOAD_SYM(gSmemBmWait, smemBmWaitFunc, gSmemHandle, "smem_bm_wait");

    DL_LOAD_SYM(gMfCsFactorySetTls, mfCsFactorySetTlsFunc, gSmemHandle, "mf_cs_factory_set_tls_info");
    DL_LOAD_SYM(gMfCsFactoryCreate, mfCsFactoryCreateFunc, gSmemHandle, "mf_cs_factory_create_store_by_url");
    DL_LOAD_SYM(gMfCsFactoryDestroy, mfCsFactoryDestroyFunc, gSmemHandle, "mf_cs_factory_destroy_store");
    DL_LOAD_SYM(gMfCsStoreUnref, mfCsStoreUnrefFunc, gSmemHandle, "mf_cs_store_unref");
    DL_LOAD_SYM(gMfCsStoreSet, mfCsStoreSetFunc, gSmemHandle, "mf_cs_store_set");
    DL_LOAD_SYM(gMfCsStoreGetStr, mfCsStoreGetStrFunc, gSmemHandle, "mf_cs_store_get_str");
    DL_LOAD_SYM(gMfCsStoreRemove, mfCsStoreRemoveFunc, gSmemHandle, "mf_cs_store_remove");

    gLoaded = true;
    return MMC_OK;
}
} // namespace mmc
} // namespace ock
