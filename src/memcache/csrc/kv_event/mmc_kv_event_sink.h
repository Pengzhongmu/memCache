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
#ifndef MEM_FABRIC_MMC_KV_EVENT_SINK_H
#define MEM_FABRIC_MMC_KV_EVENT_SINK_H

#include <string>

namespace ock {
namespace mmc {
namespace kv_event {

/**
 * KV Cache 事件下沉接口（埋点侧依赖的最小抽象）。
 *
 * 设计意图：让业务侧（MmcMetaManager 等）只依赖这一纯头文件接口，而不直接耦合
 * 具体的 KvEventPublisher / ZMQ / msgpack。带来两个好处：
 *   1. 关闭特性（MMC_ENABLE_KV_EVENTS=OFF）时，业务侧仅持有一个恒为 nullptr 的
 *      指针，零依赖、零运行时开销，也不需要在业务代码里散布 #ifdef。
 *   2. 单元测试可用 fake sink 直接验证埋点是否在正确时机、以正确的 (medium,
 *      backend_id) 粒度被触发，无需启动 ZMQ / 网络。
 *
 * 实现方（KvEventPublisher）保证所有方法非阻塞且线程安全：可被多个 MetaManager
 * RPC / 线程池线程并发调用。
 */
class IKvEventSink {
public:
    virtual ~IKvEventSink() = default;

    // 某副本(backendId)在某介质(medium)上变为可读(READABLE)后调用。
    virtual void OnStored(const std::string &objectKey, const std::string &medium, const std::string &backendId) = 0;

    // 某副本(backendId)在某介质(medium)上被物理释放后调用。
    virtual void OnRemoved(const std::string &objectKey, const std::string &medium, const std::string &backendId) = 0;

    // 节点级清空（启动/退出/成为 leader 时），通知下游丢弃本节点的脏拓扑。
    virtual void OnCleared() = 0;
};

}  // namespace kv_event
}  // namespace mmc
}  // namespace ock

#endif  // MEM_FABRIC_MMC_KV_EVENT_SINK_H
