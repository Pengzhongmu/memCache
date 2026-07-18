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

#include "mmc_heartbeat_manager.h"
#include "mmc_logger.h"
#include "mmc_msg_client_meta.h"
#include "mmc_msg_packer.h"

namespace ock {
namespace mmc {

HeartBeatManager::HeartBeatManager(const NetEnginePtr &engine, uint32_t localRank)
    : engine_(engine), localRank_(localRank)
{
}

HeartBeatManager::~HeartBeatManager()
{
    Stop();
}

Result HeartBeatManager::Start(const HeartBeatConfig &config)
{
    if (running_.load()) {
        MMC_LOG_WARN("HeartBeatManager already started");
        return MMC_OK;
    }
    if (engine_ == nullptr) {
        MMC_LOG_ERROR("HeartBeatManager: engine is nullptr");
        return MMC_NOT_INITIALIZED;
    }
    config_ = config;
    if (!config_.enabled) {
        MMC_LOG_INFO("HeartBeatManager is disabled");
        return MMC_OK;
    }
    running_.store(true);
    sendThread_ = std::thread(&HeartBeatManager::SendThreadFunc, this);
    MMC_LOG_INFO("HeartBeatManager started, interval=" << config_.intervalMs
                 << "ms, callTimeout=" << config_.callTimeoutSec
                 << "s, maxMissed=" << config_.maxMissed);
    return MMC_OK;
}

void HeartBeatManager::Stop()
{
    if (!running_.exchange(false)) {
        return;
    }
    if (sendThread_.joinable()) {
        sendThread_.join();
    }
    MMC_LOG_INFO("HeartBeatManager stopped");
}

void HeartBeatManager::WatchPeer(uint32_t rankId)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (peers_.find(rankId) != peers_.end()) {
        return;
    }
    PeerState state;
    state.missedCount = 0;
    state.alive = true;
    peers_[rankId] = state;
    MMC_LOG_INFO("HeartBeatManager: watching peer rank=" << rankId);
}

void HeartBeatManager::UnwatchPeer(uint32_t rankId)
{
    std::lock_guard<std::mutex> lock(mutex_);
    peers_.erase(rankId);
    MMC_LOG_INFO("HeartBeatManager: unwatched peer rank=" << rankId);
}

bool HeartBeatManager::IsAlive(uint32_t rankId) const
{
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = peers_.find(rankId);
    if (it == peers_.end()) {
        return false;
    }
    return it->second.alive;
}

std::vector<uint32_t> HeartBeatManager::GetAlivePeers() const
{
    std::vector<uint32_t> result;
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto &[rank, state] : peers_) {
        if (state.alive) {
            result.push_back(rank);
        }
    }
    return result;
}

void HeartBeatManager::SetTimeoutCallback(HeartBeatTimeoutCallback cb)
{
    timeoutCb_ = std::move(cb);
}

HeartBeatManager::Stats HeartBeatManager::GetStats() const
{
    Stats s;
    s.totalSent = totalSent_.load();
    s.totalTimeout = totalTimeout_.load();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto &[_, state] : peers_) {
            if (state.alive) s.aliveCount++;
        }
    }
    return s;
}

// ============================================================
// 发送线程：每轮遍历所有 peer，用 Call 探测是否存活
// ============================================================
void HeartBeatManager::SendThreadFunc()
{
    pthread_setname_np(pthread_self(), "heartbeat_send");
    MMC_LOG_INFO("HeartBeat send thread started");

    while (running_.load()) {
        std::vector<uint32_t> targets;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (const auto &[rank, _] : peers_) {
                targets.push_back(rank);
            }
        }

        for (auto rank : targets) {
            if (!running_.load()) break;

            // 手动序列化心跳请求（HeartBeatMsg 有虚函数，不能走 Call 模板的自动序列化）
            HeartBeatMsg req;
            req.seq = totalSent_.fetch_add(1);
            req.timestamp = 0;
            req.fromRank = localRank_;

            NetMsgPacker reqPacker;
            req.Serialize(reqPacker);
            std::string reqData = reqPacker.String();

            // 用 raw Call API 发送并等待回复
            char *respData = nullptr;
            uint32_t respDataLen = 0;
            auto result = engine_->Call(rank, req.msgId,
                                        reqData.c_str(), reqData.length(),
                                        &respData, respDataLen,
                                        config_.callTimeoutSec);

            // 释放 response 内存（engine_->Call 内部 malloc 的）
            if (respData != nullptr) {
                free(respData);
                respData = nullptr;
            }

            // 检查结果并更新状态
            uint32_t timeoutRank = UINT32_MAX;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                auto it = peers_.find(rank);
                if (it == peers_.end()) continue;

                if (result == MMC_OK) {
                    it->second.missedCount = 0;
                    if (!it->second.alive) {
                        MMC_LOG_INFO("HeartBeat: rank=" << rank << " is back online");
                        it->second.alive = true;
                    }
                } else {
                    it->second.missedCount++;
                    MMC_LOG_DEBUG("HeartBeat: rank=" << rank << " missed="
                                  << it->second.missedCount << ", result=" << result);
                    if (it->second.missedCount >= config_.maxMissed && it->second.alive) {
                        MMC_LOG_WARN("HeartBeat: rank=" << rank << " is offline, missed="
                                     << it->second.missedCount);
                        it->second.alive = false;
                        totalTimeout_++;
                        timeoutRank = rank;
                    }
                }
            }

            // 在锁外执行超时回调
            if (timeoutRank != UINT32_MAX && timeoutCb_) {
                timeoutCb_(timeoutRank);
            }
        }

        if (running_.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(config_.intervalMs));
        }
    }
    MMC_LOG_INFO("HeartBeat send thread exited");
}

} // namespace mmc
} // namespace ock
