/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 */
#ifndef MEM_FABRIC_MMC_NET_LINK_ACC_H
#define MEM_FABRIC_MMC_NET_LINK_ACC_H

#include "mmc_net_engine.h"
#include "mmc_net_common_acc.h"
#include "mmc_mf_acc_api.h"

namespace ock {
namespace mmc {
class NetLinkAcc final : public NetLink {
public:
    /**
     * @param adoptExistingRef  if true, accLink already has +1 ref from mf_acc_server_connect_peer and this object
     *                            consumes it (dtor will unref once). If false, ctor bumps ref for server accept path.
     */
    NetLinkAcc(int32_t id, mf_acc_link_t *accLink, bool adoptExistingRef);
    ~NetLinkAcc() override;

    int32_t Id() const override;

    mf_acc_link_t *AccLink() const
    {
        return accLink_;
    }

private:
    const int32_t id_;
    mf_acc_link_t *accLink_;
};

inline int32_t NetLinkAcc::Id() const
{
    return id_;
}
} // namespace mmc
} // namespace ock

#endif
