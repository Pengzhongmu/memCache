/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 */
#include "mmc_net_link_acc.h"

namespace ock {
namespace mmc {

NetLinkAcc::NetLinkAcc(int32_t id, mf_acc_link_t *accLink, bool adoptExistingRef) : id_(id), accLink_(accLink)
{
    if (accLink_ != nullptr && !adoptExistingRef) {
        MFAccTcpApi::LinkRef(accLink_);
    }
}

NetLinkAcc::~NetLinkAcc()
{
    if (accLink_ != nullptr) {
        MFAccTcpApi::LinkUnref(accLink_);
        accLink_ = nullptr;
    }
}

} // namespace mmc
} // namespace ock
