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
#include <algorithm>
#include <numeric>
#include <vector>
#include <cstdint>
#include <string>
#include "mmc_logger.h"
#include "mmc_ptracer.h"
#include "dl_dfc_api.h"
// #include "dfc.h"
#include "mmc_dfc_proxy.h"

namespace ock {
namespace mmc {
std::map<std::string, MmcRef<MmcDfcProxy>> MmcDfcProxyFactory::instances_;
std::mutex MmcDfcProxyFactory::instanceMutex_;

Result MmcDfcProxy::InitDfc(const char *path)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (started_) {
        MMC_LOG_INFO("MmcDfcProxy " << name_ << " already init");
        return MMC_OK;
    }

    if (path == nullptr || strlen(path) == 0) {
        MMC_LOG_ERROR("dfc path is empty");
        return MMC_INVALID_PARAM;
    }

    Result result = DlDfcApi::LoadLibrary();
    if (result != MMC_OK) {
        MMC_LOG_ERROR("Failed to load dfc library, error: " << result);
        return result;
    }

    std::string dfcPath = std::string(path);
    if (dfcPath.back() != '/') {
        dfcPath += '/';
    }
    dfcPath += "dfc_kv_socket.s";
    kv_worker_mode mode = KV_CONVERGENCE;

    result = DlDfcApi::DfcClientInit(mode);
    if (result != MMC_OK) {
        MMC_LOG_ERROR("Failed to init dfc, error: " << result);
        DlDfcApi::CleanupLibrary();
        return result;
    }

    started_ = true;
    return MMC_OK;
}

void MmcDfcProxy::DestroyDfc()
{
    // std::lock_guard<std::mutex> lock(mutex_);
    if (started_) {
        DlDfcApi::CleanupLibrary();
        started_ = false;
    }
}

Result MmcDfcProxy::Put(const std::string &key, void *buf, size_t length)
{
    // std::lock_guard<std::mutex> lock(mutex_);
    MMC_ASSERT_RETURN(started_, MMC_NOT_INITIALIZED);
    MMC_ASSERT_RETURN(buf != nullptr, MMC_INVALID_PARAM);
    MMC_ASSERT_RETURN(!key.empty(), MMC_INVALID_PARAM);

    dfc_options options = NO_POLICY;
    uint32_t flags = 0;
    // MMC_LOG_ERROR("===========dfc_put: " << key);
    TP_TRACE_BEGIN(TP_MMC_DFC_PUT);
    int32_t ret = DlDfcApi::DfcPut(key.c_str(), buf, length, options, flags);
    TP_TRACE_END(TP_MMC_DFC_PUT, ret);
    // MMC_LOG_ERROR("===========dfc_put end: " << key);
    return ret;
}

Result MmcDfcProxy::Get(const std::string &key, void *buf, size_t length)
{
    // std::lock_guard<std::mutex> lock(mutex_);
    MMC_ASSERT_RETURN(started_, MMC_NOT_INITIALIZED);
    MMC_ASSERT_RETURN(buf != nullptr, MMC_INVALID_PARAM);
    MMC_ASSERT_RETURN(!key.empty(), MMC_INVALID_PARAM);

    dfc_options options = NO_POLICY;
    uint32_t flags = 0;
    // MMC_LOG_ERROR("===========dfc_get: " << key);
    TP_TRACE_BEGIN(TP_MMC_DFC_GET);
    int32_t ret = DlDfcApi::DfcGet(key.c_str(), buf, length, options, flags);
    TP_TRACE_END(TP_MMC_DFC_GET, ret);
    // MMC_LOG_ERROR("===========dfc_get end: " << key);
    return ret;
}

Result MmcDfcProxy::Exist(const std::string &key)
{
    // std::lock_guard<std::mutex> lock(mutex_);
    MMC_ASSERT_RETURN(started_, false);
    MMC_ASSERT_RETURN(!key.empty(), false);

    uint32_t flags = 0;
    // MMC_LOG_ERROR("===========dfc_exist: " << key);
    TP_TRACE_BEGIN(TP_MMC_DFC_EXIST);
    int32_t ret = DlDfcApi::DfcExist(key.c_str(), flags);
    TP_TRACE_END(TP_MMC_DFC_EXIST, MMC_OK);
    // MMC_LOG_ERROR("===========dfc_exist end: " << key);
    return ret;
}

Result MmcDfcProxy::Delete(const std::string &key)
{
    // std::lock_guard<std::mutex> lock(mutex_);
    MMC_ASSERT_RETURN(started_, MMC_NOT_INITIALIZED);
    MMC_ASSERT_RETURN(!key.empty(), MMC_INVALID_PARAM);

    uint32_t flags = 0;
    // MMC_LOG_ERROR("===========dfc_delete: " << key);
    TP_TRACE_BEGIN(TP_MMC_DFC_DELETE);
    int32_t ret = DlDfcApi::DfcDelete(key.c_str(), flags);
    TP_TRACE_END(TP_MMC_DFC_DELETE, ret);
    // MMC_LOG_ERROR("===========dfc_delete end: " << key);
    return ret;
}

Result MmcDfcProxy::GetLength(const std::string &key, size_t &length)
{
    // std::lock_guard<std::mutex> lock(mutex_);
    MMC_ASSERT_RETURN(started_, MMC_NOT_INITIALIZED);
    MMC_ASSERT_RETURN(!key.empty(), MMC_INVALID_PARAM);

    uint32_t flags = 0;
    size_t tempLength = 0;
    // MMC_LOG_ERROR("===========dfc_get_length: " << key);
    TP_TRACE_BEGIN(TP_MMC_DFC_LENGTH);
    int32_t ret = DlDfcApi::DfcGetLength(key.c_str(), &tempLength, flags);
    TP_TRACE_END(TP_MMC_DFC_LENGTH, ret);
    // MMC_LOG_ERROR("===========dfc_get_length end: " << key);
    if (ret == 0) {
        length = tempLength;
        return MMC_OK;
    }
    return MMC_ERROR;
}

Result MmcDfcProxy::BatchPut(const std::vector<std::string> &keys, const std::vector<void *> &bufs,
    const std::vector<size_t> &lengths, std::vector<int> &results)
{
    // std::lock_guard<std::mutex> lock(mutex_);
    MMC_ASSERT_RETURN(started_, MMC_NOT_INITIALIZED);
    MMC_ASSERT_RETURN(!keys.empty(), MMC_INVALID_PARAM);
    MMC_ASSERT_RETURN(keys.size() == bufs.size(), MMC_INVALID_PARAM);
    MMC_ASSERT_RETURN(keys.size() == lengths.size(), MMC_INVALID_PARAM);

    const uint32_t keysCount = static_cast<uint32_t>(keys.size());
    std::vector<const char *> keyPtrs;
    keyPtrs.reserve(keysCount);
    for (const auto &key : keys) {
        keyPtrs.emplace_back(key.c_str());
    }
    std::vector<void *> bufferPtrs(bufs.begin(), bufs.end());
    std::vector<size_t> lengthCopy(lengths.begin(), lengths.end());

    dfc_options options = NO_POLICY;
    uint32_t flags = 0;

    // std::string allKeys;
    // for (const auto &key : keys) {
    //     if (!allKeys.empty()) {
    //         allKeys += ", ";
    //     }
    //     allKeys += key;
    // }
    // MMC_LOG_ERROR("===========dfc_batch_put: " << allKeys);
    TP_TRACE_BEGIN(TP_MMC_DFC_BATCH_PUT);
    int32_t ret = DlDfcApi::DfcBatchPut(keyPtrs.data(), keysCount, bufferPtrs.data(), lengthCopy.data(), results.data(), options,
        flags);
    TP_TRACE_END(TP_MMC_DFC_BATCH_PUT, ret);
    // MMC_LOG_ERROR("===========dfc_batch_put end: " << allKeys);
    return ret;
}

Result MmcDfcProxy::BatchGet(const std::vector<std::string> &keys, void **bufs,
    std::vector<size_t> &lengths, std::vector<int> &results)
{
    // std::lock_guard<std::mutex> lock(mutex_);
    MMC_ASSERT_RETURN(started_, MMC_NOT_INITIALIZED);
    MMC_ASSERT_RETURN(!keys.empty(), MMC_INVALID_PARAM);
    MMC_ASSERT_RETURN(keys.size() == lengths.size(), MMC_INVALID_PARAM);

    const uint32_t keysCount = static_cast<uint32_t>(keys.size());
    std::vector<const char *> keyPtrs;
    keyPtrs.reserve(keysCount);
    for (const auto &key : keys) {
        keyPtrs.emplace_back(key.c_str());
    }

    dfc_options options = NO_POLICY;
    uint32_t flags = 0;

    // std::string allKeys;
    // for (const auto &key : keys) {
    //     if (!allKeys.empty()) {
    //         allKeys += ", ";
    //     }
    //     allKeys += key;
    // }
    // MMC_LOG_ERROR("===========dfc_batch_get: " << allKeys);
    TP_TRACE_BEGIN(TP_MMC_DFC_BATCH_GET);
    int32_t ret = DlDfcApi::DfcBatchGet(keyPtrs.data(), keysCount, bufs, lengths.data(), results.data(), options,
        flags);
    TP_TRACE_END(TP_MMC_DFC_BATCH_GET, ret);
    // MMC_LOG_ERROR("===========dfc_batch_get end: " << allKeys);
    return ret;
}

Result MmcDfcProxy::BatchGetFree(void **bufs, int keysCount)
{
    MMC_ASSERT_RETURN(started_, MMC_NOT_INITIALIZED);

    TP_TRACE_BEGIN(TP_MMC_DFC_BATCH_FREE);
    int32_t ret = DlDfcApi::DfcBatchFreeAddress(bufs, keysCount);
    TP_TRACE_END(TP_MMC_DFC_BATCH_FREE, ret);
    return ret;
}

Result MmcDfcProxy::BatchExist(const std::vector<std::string> &keys, bool *results)
{
    // std::lock_guard<std::mutex> lock(mutex_);
    MMC_ASSERT_RETURN(started_, MMC_NOT_INITIALIZED);
    MMC_ASSERT_RETURN(!keys.empty(), MMC_INVALID_PARAM);

    const uint32_t keysCount = static_cast<uint32_t>(keys.size());
    std::vector<const char *> keyPtrs;
    keyPtrs.reserve(keysCount);
    for (const auto &key : keys) {
        keyPtrs.emplace_back(key.c_str());
    }

    uint32_t flags = 0;

    // std::string allKeys;
    // for (const auto &key : keys) {
    //     if (!allKeys.empty()) {
    //         allKeys += ", ";
    //     }
    //     allKeys += key;
    // }
    // MMC_LOG_ERROR("===========dfc_batch_exist: " << allKeys);
    TP_TRACE_BEGIN(TP_MMC_DFC_BATCH_EXIST);
    int32_t ret = DlDfcApi::DfcBatchExist(keyPtrs.data(), keysCount, results, flags);
    TP_TRACE_END(TP_MMC_DFC_BATCH_EXIST, ret);
    // MMC_LOG_ERROR("===========dfc_batch_exist end: " << allKeys);
    return ret;
}

Result MmcDfcProxy::BatchDelete(const std::vector<std::string> &keys, std::vector<int32_t> &results)
{
    // std::lock_guard<std::mutex> lock(mutex_);
    MMC_ASSERT_RETURN(started_, MMC_NOT_INITIALIZED);
    MMC_ASSERT_RETURN(!keys.empty(), MMC_INVALID_PARAM);

    const uint32_t keysCount = static_cast<uint32_t>(keys.size());
    std::vector<const char *> keyPtrs;
    keyPtrs.reserve(keysCount);
    for (const auto &key : keys) {
        keyPtrs.emplace_back(key.c_str());
    }

    uint32_t flags = 0;

    // std::string allKeys;
    // for (const auto &key : keys) {
    //     if (!allKeys.empty()) {
    //         allKeys += ", ";
    //     }
    //     allKeys += key;
    // }
    // MMC_LOG_ERROR("===========dfc_batch_delete: " << allKeys);
    TP_TRACE_BEGIN(TP_MMC_DFC_BATCH_DELETE);
    int32_t ret = DlDfcApi::DfcBatchDelete(keyPtrs.data(), keysCount, results.data(), flags);
    TP_TRACE_END(TP_MMC_DFC_BATCH_DELETE, ret);
    // MMC_LOG_ERROR("===========dfc_batch_delete end: " << allKeys);
    return ret;
}

Result MmcDfcProxy::BatchGetLength(const std::vector<std::string> &keys, std::vector<size_t> &lengths,
    std::vector<int32_t> &results)
{
    // std::lock_guard<std::mutex> lock(mutex_);
    MMC_ASSERT_RETURN(started_, MMC_NOT_INITIALIZED);
    MMC_ASSERT_RETURN(!keys.empty(), MMC_INVALID_PARAM);

    const uint32_t keysCount = static_cast<uint32_t>(keys.size());
    std::vector<const char *> keyPtrs;
    keyPtrs.reserve(keysCount);
    for (const auto &key : keys) {
        keyPtrs.emplace_back(key.c_str());
    }

    lengths.assign(keysCount, 0);
    uint32_t flags = 0;

    // std::string allKeys;
    // for (const auto &key : keys) {
    //     if (!allKeys.empty()) {
    //         allKeys += ", ";
    //     }
    //     allKeys += key;
    // }
    // MMC_LOG_ERROR("===========dfc_batch_get_length: " << allKeys);
    TP_TRACE_BEGIN(TP_MMC_DFC_BATCH_LENGTH);
    int32_t ret = DlDfcApi::DfcBatchGetLength(keyPtrs.data(), keysCount, lengths.data(), results.data(), flags);
    TP_TRACE_END(TP_MMC_DFC_BATCH_LENGTH, ret);
    // MMC_LOG_ERROR("===========dfc_batch_get_length end: " << allKeys);
    return ret;
}
}
}