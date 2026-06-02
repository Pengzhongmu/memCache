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
#ifndef MEM_FABRIC_MMC_META_SERVICE_DEFAULT_H
#define MEM_FABRIC_MMC_META_SERVICE_DEFAULT_H

#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "mmc_def.h"
#include "mmc_global_allocator.h"
#include "mmc_meta_net_server.h"
#include "mmc_meta_mgr_proxy.h"
#include "mmc_periodic_task.h"
#include "mmc_ubs_io_proxy.h"
#include "smem_config_store.h"
#include "kv_event/mmc_kv_event_publisher.h"

namespace ock {
namespace mmc {
class MmcMetaService : public MmcReferable {
public:
    explicit MmcMetaService(const std::string &name) : name_(name), options_{} {}

    Result Start(const mmc_meta_service_config_t &options);

    void Stop();

    Result BmRegister(uint32_t rank, std::vector<uint16_t> mediaType, std::vector<uint64_t> bm,
                      std::vector<uint64_t> capacity, std::map<std::string, MmcMemBlobDesc> &blobMap);

    Result BmUnregister(uint32_t rank, uint16_t mediaType);

    Result ClearResource(uint32_t rank);

    const std::string &Name() const;

    const mmc_meta_service_config_t &Options() const;

    const MmcMetaMgrProxyPtr &GetMetaMgrProxy() const;

    bool IsConfigStoreReady() const;

    Result GetMetadata(const std::string &key, std::string &value, int64_t timeoutMs = 0);

    Result PutMetadata(const std::string &key, const std::string &value);

    Result DeleteMetadata(const std::string &key);

    // RFC #1527 KV cache 事件发布（opt-in）。OFF 构建或未启用时为 no-op/默认值。
    // SetPublishActive 供 HA 仅 leader 发布的门控（process 主循环按 leader 角色调用）。
    void SetPublishActive(bool active);
    bool KvEventsEnabled() const;
    kv_event::KvEventStats GetKvEventStats() const;
    // 发布节点级 cleared 事件（启动完成 / 成为 leader / 退出前）。内部按 active 门控，
    // 非 leader / 未启用时为 no-op。
    void PublishClearedEvent();

private:
    MetaNetServerPtr metaNetServer_;
    MmcMetaMgrProxyPtr metaMgrProxy_;
    MMCMetaBackUpMgrPtr metaBackUpMgrPtr_;
    MmcUbsIoProxyPtr ubsIoProxyPtr_;
    std::unique_ptr<MmcPeriodicTask> periodicTask_;

    std::mutex mutex_;
    bool started_ = false;
    std::string name_;
    mmc_meta_service_config_t options_;
    std::unordered_map<uint32_t, std::unordered_set<uint16_t>> rankMediaTypeMap_;
    std::unordered_map<std::string, std::string> metadata_;
    ock::smem::StorePtr confStore_ = nullptr;
#ifdef MMC_ENABLE_KV_EVENTS
    std::unique_ptr<kv_event::KvEventPublisher> kvEventPublisher_;
#endif

    bool StartPeriodicTask(const std::string &taskName, uint32_t intervalSeconds, MmcPeriodicTask::Task task);
    void StopPeriodicTask();
    void StartMetricsReportTask();
};
inline const std::string &MmcMetaService::Name() const
{
    return name_;
}

inline const mmc_meta_service_config_t &MmcMetaService::Options() const
{
    return options_;
}

inline const MmcMetaMgrProxyPtr &MmcMetaService::GetMetaMgrProxy() const
{
    return metaMgrProxy_;
}

inline bool MmcMetaService::IsConfigStoreReady() const
{
    return confStore_ != nullptr;
}

using MmcMetaServiceDefaultPtr = MmcRef<MmcMetaService>;
} // namespace mmc
} // namespace ock

#endif // MEM_FABRIC_MMC_META_SERVICE_DEFAULT_H
