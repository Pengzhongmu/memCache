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
#ifndef __SMEM_HYBM_CORE_API_H__
#define __SMEM_HYBM_CORE_API_H__

#include "include/smem_bm_def.h"
#include "mf_smem_cs_capi.h"
#include "mmc_common_includes.h"

namespace ock {
namespace mmc {

using smemInitFunc = int32_t (*)(uint32_t);
using smemUnInitFunc = void (*)();
using smemSetExternLoggerFunc = int32_t (*)(void (*)(int level, const char *));
using smemSetLogLevelFunc = int32_t (*)(int);
using smemGetLastErrMsgFunc = const char *(*)();
using smemGetAndClearLastErrMsgFunc = const char *(*)();

using smemBmConfigInitFunc = int32_t (*)(smem_bm_config_t *);
using smemBmInitFunc = int32_t (*)(const char *, uint32_t, uint16_t, const smem_bm_config_t *);
using smemBmUnInitFunc = void (*)(uint32_t);
using smemBmGetRankIdFunc = uint32_t (*)();
using smemBmCreateFunc = smem_bm_t (*)(uint32_t, uint32_t, smem_bm_data_op_type_t, uint64_t, uint64_t, uint32_t);
using smemBmCreate2Func = smem_bm_t (*)(uint32_t, const smem_bm_create_option_t *);
using smemBmDestroyFunc = void (*)(smem_bm_t);
using smemBmJoinFunc = int32_t (*)(smem_bm_t, uint32_t);
using smemBmLeaveFunc = int32_t (*)(smem_bm_t, uint32_t);
using smemBmGetLocalMemSizeFunc = uint64_t (*)(smem_bm_t);
using smemBmPtrFunc = void *(*)(smem_bm_t, uint16_t);
using smemBmPtrByMemTypeFunc = void *(*)(smem_bm_t, smem_bm_mem_type_t, uint16_t);
using smemBmGetLocalMemSizeByMemTypeFunc = uint64_t (*)(smem_bm_t, smem_bm_mem_type_t);
using smemBmCopyParamsFunc = int32_t (*)(smem_bm_t, smem_copy_params_t *, smem_bm_copy_type_t, uint32_t);
using smemBmCopyBatchFunc = int32_t (*)(smem_bm_t, smem_batch_copy_params_t *, smem_bm_copy_type_t, uint32_t);
using smemBmRegisterUserMemFunc = int32_t (*)(smem_bm_t, uint64_t, uint64_t);
using smemBmUnregisterUserMemFunc = int32_t (*)(smem_bm_t, uint64_t);
using smemBmWaitFunc = int32_t (*)(smem_bm_t);

using mfCsFactorySetTlsFunc = void (*)(const smem_tls_config_t *);
using mfCsFactoryCreateFunc = mf_cs_store_t *(*)(const char *, int32_t);
using mfCsFactoryDestroyFunc = void (*)(const char *);
using mfCsStoreUnrefFunc = void (*)(mf_cs_store_t *);
using mfCsStoreSetFunc = int32_t (*)(mf_cs_store_t *, const char *, const char *);
using mfCsStoreGetStrFunc = int32_t (*)(mf_cs_store_t *, const char *, char *, uint32_t, uint32_t *, int64_t);
using mfCsStoreRemoveFunc = int32_t (*)(mf_cs_store_t *, const char *);

class MFSmemApi {
public:
    static Result LoadLibrary(const std::string &libDirPath);

    /**
     * @brief Initialize the smem running environment
     *
     * @param flags            [in] optional flags, reserved
     * @return 0 if successful,
     */
    static int32_t SmemInit(uint32_t flags)
    {
        return gSmemInit(flags);
    }

    /**
     * @brief Set external log function, user can set customized logger function,
     * in the customized logger function, user can use unified logger utility,
     * then the log message can be written into the same log file as caller's,
     * if it is not set, acc_links log message will be printed to stdout.
     *
     * level description:
     * 0 DEBUG,
     * 1 INFO,
     * 2 WARN,
     * 3 ERROR
     *
     * @param func             [in] external logger function
     * @return 0 if successful
     */
    static int32_t SmemSetExternLogger(void (*func)(int level, const char *msg))
    {
        return gSmemSetExternLogger(func);
    }

    /**
     * @brief set log print level
     *
     * @param level            [in] log level, 0:debug 1:info 2:warn 3:error
     * @return 0 if successful
     */
    static int32_t SmemSetLogLevel(int level)
    {
        return gSmemSetLogLevel(level);
    }

    /**
     * @brief Un-Initialize the smem running environment
     */
    static void SmemUninit()
    {
        gSmemUnInit();
    }

    /**
     * @brief Get the last error message
     *
     * @return last error message
     */
    static const char *SmemGetLastErrMsg()
    {
        return gSemGetLastErrMsg();
    }

    /**
     * @brief Get the last error message and clear
     *
     * @return last error message
     */
    static const char *smem_get_and_clear_last_err_msg()
    {
        return gSmemGetAndClearLastErrMsg();
    }

    /**
     * @brief Set the config to default values
     *
     * @param config           [in] the config to be set
     * @return 0 if successful
     */
    static int32_t SmemBmConfigInit(smem_bm_config_t *config)
    {
        return gSmemBmConfigInit(config);
    }

    /**
     * @brief Initialize Big Memory library, which composes device memory on many NPUs and host memory on many hosts
     * into global shared memory space for high throughput data store or data transfer.
     * For instance, user can store KVCache into the global shared memory for reuse. i.e. Once a worker generates
     * the KVBlocks then copy to global shared memory space, other workers can read it
     * by data copy as well.
     *
     * @param storeURL         [in] configure store url for control, e.g. tcp:://ip:port
     * @param worldSize        [in] number of guys participating
     * @param deviceId         [in] device id
     * @param config           [in] extract config
     * @return 0 if successful
     */
    static int32_t SmemBmInit(const char *storeURL, uint32_t worldSize, uint16_t deviceId,
                              const smem_bm_config_t *config)
    {
        return gSmemBmInit(storeURL, worldSize, deviceId, config);
    }

    /**
     * @brief Un-initialize the Big Memory library
     *
     * @param flags            [in] optional flags, not used yet
     */
    static void SmemBmUninit(uint32_t flags);

    /**
     * @brief Get the rank id, assigned during initialization i.e. after call <i>smem_bm_init</i>
     *
     * @return rank id if successful, UINT32_MAX is returned if failed
     */
    static uint32_t SmemBmGetRankId(void)
    {
        return gSmemBmGetRankId();
    }

    /**
     * @brief Create a Big Memory object locally after initialized, this only create local memory segment and after
     * call <i>smem_bm_join</i> the local memory segment will be joined into global space. One Big Memory object is
     * a global memory space, data operation does work across different Big Memory object.
     * We need to specify different <i>id</i> for different Big Memory object.
     *
     * @param id               [in] identity of the Big Memory object
     * @param memberSize       [in] number of guys participating, which should equal or less the world size
     * @param memType          [in] memory type, device HBM memory, host dram memory or both
     * @param dataOpType       [in] data operation type, SDMA or RoCE etc
     * @param localMemorySize  [in] the size of local memory contributes to Big Memory object
     * @param flags            [in] optional flags
     * @return Big Memory object handle if successful, nullptr if failed
     */
    static smem_bm_t SmemBmCreate(uint32_t id, uint32_t memberSize, smem_bm_data_op_type_t dataOpType,
                                  uint64_t localDRAMSize, uint64_t localHBMSize, uint32_t flags)
    {
        return gSmemBmCreate(id, memberSize, dataOpType, localDRAMSize, localHBMSize, flags);
    }

    static smem_bm_t SmemBmCreate2(uint32_t id, const smem_bm_create_option_t *option)
    {
        return gSmemBmCreate2(id, option);
    }

    /**
     * @brief Destroy the Big Memory object
     *
     * @param handle           [in] the Big Memory object to be destroyed
     */
    static void SmemBmDestroy(smem_bm_t handle)
    {
        return gSmemBmDestroy(handle);
    }

    /**
     * @brief Join to global Big Memory space actively, after this, we can operate on the global space,
     * i.e. use <i>smem_bm_ptr</i> to get peer gva address and use <i>smem_bm_copy</i> to do data copy
     *
     * @param handle           [in] Big Memory object handle created by <i>smem_bm_create</i>
     * @param flags            [in] optional flags
     * @return 0 if successful
     */
    static int32_t SmemBmJoin(smem_bm_t handle, uint32_t flags)
    {
        return gSmemBmJoin(handle, flags);
    }

    /**
     * @brief Leave the global Big Memory space actively, after this, we cannot operate on the global space anymore
     *
     * @param handle           [in] Big Memory object handle created by <i>SmemBmcreate</i>
     * @param flags            [in] optional flags
     * @return 0 if successful
     */
    static int32_t SmemBmLeave(smem_bm_t handle, uint32_t flags)
    {
        return gSmemBmLeave(handle, flags);
    }

    /**
     * @brief Get peer gva of peer memory segment by rank id
     *
     * @param handle           [in] Big Memory object handle created by <i>smem_bm_create</i>
     * @param peerRankId       [in] rank id of peer
     * @return ptr of peer gva
     */
    static void *SmemBmPtr(smem_bm_t handle, uint16_t peerRankId)
    {
        return gSmemBmPtr(handle, peerRankId);
    }

    static void *SmemBmPtrByMemType(smem_bm_t handle, smem_bm_mem_type_t memType, uint16_t peerRankId)
    {
        return gSmemBmPtrByMemType(handle, memType, peerRankId);
    }

    static uint64_t SmemBmGetLocalMemSizeByMemType(smem_bm_t handle, smem_bm_mem_type_t memType)
    {
        return gSmemBmGetLocalMemSizeByMemType(handle, memType);
    }

    static int32_t SmemBmCopy(smem_bm_t handle, smem_copy_params_t *params, smem_bm_copy_type_t t, uint32_t flags)
    {
        return gSmemBmCopyParams(handle, params, t, flags);
    }

    static int32_t SmemBmCopyBatch(smem_bm_t handle, smem_batch_copy_params_t *params, smem_bm_copy_type_t t,
                                   uint32_t flags)
    {
        return gSmemBmCopyBatch(handle, params, t, flags);
    }

    static int32_t SmemBmRegisterUserMem(smem_bm_t handle, uint64_t addr, uint64_t size)
    {
        return gSmemBmRegisterUserMem(handle, addr, size);
    }

    static int32_t SmemBmUnregisterUserMem(smem_bm_t handle, uint64_t addr)
    {
        return gSmemBmUnregisterUserMem(handle, addr);
    }

    static int32_t SmemBmWait(smem_bm_t handle)
    {
        return gSmemBmWait(handle);
    }

    static void MfCsFactorySetTlsInfo(const smem_tls_config_t *tls)
    {
        gMfCsFactorySetTls(tls);
    }

    static mf_cs_store_t *MfCsFactoryCreateStoreByUrl(const char *storeUrl, int32_t isServer)
    {
        return gMfCsFactoryCreate(storeUrl, isServer);
    }

    static void MfCsFactoryDestroyStore(const char *storeUrl)
    {
        gMfCsFactoryDestroy(storeUrl);
    }

    static void MfCsStoreUnref(mf_cs_store_t *store)
    {
        gMfCsStoreUnref(store);
    }

    static int32_t MfCsStoreSet(mf_cs_store_t *store, const char *key, const char *value)
    {
        return gMfCsStoreSet(store, key, value);
    }

    static int32_t MfCsStoreGetStr(mf_cs_store_t *store, const char *key, char *valueOut, uint32_t valueCap,
                                   uint32_t *valueLen, int64_t timeoutMs)
    {
        return gMfCsStoreGetStr(store, key, valueOut, valueCap, valueLen, timeoutMs);
    }

    static int32_t MfCsStoreRemove(mf_cs_store_t *store, const char *key)
    {
        return gMfCsStoreRemove(store, key);
    }

private:
    static std::mutex gMutex;
    static bool gLoaded;
    static void *gSmemHandle;
    static const char *gSmemLibName;

    static smemInitFunc gSmemInit;
    static smemUnInitFunc gSmemUnInit;
    static smemSetExternLoggerFunc gSmemSetExternLogger;
    static smemSetLogLevelFunc gSmemSetLogLevel;
    static smemGetLastErrMsgFunc gSemGetLastErrMsg;
    static smemGetAndClearLastErrMsgFunc gSmemGetAndClearLastErrMsg;

    static smemBmConfigInitFunc gSmemBmConfigInit;
    static smemBmInitFunc gSmemBmInit;
    static smemBmUnInitFunc gSmemBmUnInit;
    static smemBmGetRankIdFunc gSmemBmGetRankId;
    static smemBmCreateFunc gSmemBmCreate;
    static smemBmCreate2Func gSmemBmCreate2;
    static smemBmDestroyFunc gSmemBmDestroy;
    static smemBmJoinFunc gSmemBmJoin;
    static smemBmLeaveFunc gSmemBmLeave;
    static smemBmPtrFunc gSmemBmPtr;
    static smemBmPtrByMemTypeFunc gSmemBmPtrByMemType;
    static smemBmGetLocalMemSizeByMemTypeFunc gSmemBmGetLocalMemSizeByMemType;
    static smemBmCopyParamsFunc gSmemBmCopyParams;
    static smemBmCopyBatchFunc gSmemBmCopyBatch;
    static smemBmRegisterUserMemFunc gSmemBmRegisterUserMem;
    static smemBmUnregisterUserMemFunc gSmemBmUnregisterUserMem;
    static smemBmWaitFunc gSmemBmWait;

    static mfCsFactorySetTlsFunc gMfCsFactorySetTls;
    static mfCsFactoryCreateFunc gMfCsFactoryCreate;
    static mfCsFactoryDestroyFunc gMfCsFactoryDestroy;
    static mfCsStoreUnrefFunc gMfCsStoreUnref;
    static mfCsStoreSetFunc gMfCsStoreSet;
    static mfCsStoreGetStrFunc gMfCsStoreGetStr;
    static mfCsStoreRemoveFunc gMfCsStoreRemove;
};
} // namespace mmc
} // namespace ock

#endif // __SMEM_HYBM_CORE_API_H__