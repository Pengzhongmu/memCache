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

#ifndef MMC_HEARTBEAT_MANAGER_H
#define MMC_HEARTBEAT_MANAGER_H

#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

#include "mmc_meta_common.h"
#include "mmc_net_engine.h"

namespace ock {
namespace mmc {

struct HeartBeatConfig {
    uint32_t intervalMs = 2000;   // 每轮心跳间隔
    uint32_t callTimeoutSec = 1;  // 每次 Call 超时秒数
    uint32_t maxMissed = 3;       // 连续失败次数阈值
    bool enabled = true;
};

// 心跳超时回调：参数 = 超时的 rankId
using HeartBeatTimeoutCallback = std::function<void(uint32_t rankId)>;

class HeartBeatManager : public MmcReferable {
public:
    explicit HeartBeatManager(const NetEnginePtr &engine, uint32_t localRank);
    ~HeartBeatManager() override;

    Result Start(const HeartBeatConfig &config);
    void Stop();

    void WatchPeer(uint32_t rankId);
    void UnwatchPeer(uint32_t rankId);

    bool IsAlive(uint32_t rankId) const;
    std::vector<uint32_t> GetAlivePeers() const;

    void SetTimeoutCallback(HeartBeatTimeoutCallback cb);

    struct Stats {
        uint64_t totalSent = 0;
        uint64_t totalTimeout = 0;
        size_t aliveCount = 0;
    };
    Stats GetStats() const;

private:
    void SendThreadFunc();

    NetEnginePtr engine_;
    uint32_t localRank_;
    std::atomic<bool> running_{false};
    std::thread sendThread_;
    mutable std::mutex mutex_;
    HeartBeatConfig config_;

    struct PeerState {
        uint32_t missedCount = 0;
        bool alive = false;
    };
    std::unordered_map<uint32_t, PeerState> peers_;

    std::atomic<uint64_t> totalSent_{0};
    std::atomic<uint64_t> totalTimeout_{0};

    HeartBeatTimeoutCallback timeoutCb_{nullptr};
};

} // namespace mmc
} // namespace ock

#endif // MMC_HEARTBEAT_MANAGER_H
