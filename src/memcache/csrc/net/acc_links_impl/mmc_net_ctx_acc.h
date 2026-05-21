/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 */
#ifndef MMC_NET_CTX_ACC_H
#define MMC_NET_CTX_ACC_H

#include <vector>
#include "mmc_net_engine.h"
#include "mmc_net_common_acc.h"
#include "mmc_mf_acc_api.h"

namespace ock {
namespace mmc {
class NetContextAcc final : public NetContext {
public:
    NetContextAcc(AccMsgHeader hdr, std::vector<uint8_t> body, AccTcpLink *link);
    ~NetContextAcc() override;

    int32_t Reply(int16_t responseCode, const char *respData, uint32_t &respDataLen) override;

    uint32_t SeqNo() const override;

    int16_t OpCode() const override;

    int16_t SrcRankId() const override;

    uint32_t DataLen() const override;

    void *Data() const override;

private:
    AccMsgHeader hdr_{};
    std::vector<uint8_t> body_;
    AccTcpLink *link_ = nullptr;
};
using NetContextAccPtr = MmcRef<NetContextAcc>;

} // namespace mmc
} // namespace ock

#endif
