/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 */
#include <cstring>
#include "mmc_net_ctx_acc.h"

namespace ock {
namespace mmc {

NetContextAcc::NetContextAcc(mf_acc_msg_header_t hdr, std::vector<uint8_t> body, mf_acc_link_t *link)
    : hdr_(hdr), body_(std::move(body)), link_(link)
{
    if (link_ != nullptr) {
        MFAccTcpApi::LinkRef(link_);
    }
}

NetContextAcc::~NetContextAcc()
{
    if (link_ != nullptr) {
        MFAccTcpApi::LinkUnref(link_);
        link_ = nullptr;
    }
}

int32_t NetContextAcc::Reply(int16_t responseCode, const char *respData, uint32_t &respDataLen)
{
    mf_acc_databuf_t *db = MFAccTcpApi::DatabufCreateAlloc(respDataLen);
    MMC_ASSERT_RETURN(db != nullptr, MMC_NEW_OBJECT_FAILED);
    MMC_ASSERT_RETURN(MFAccTcpApi::DatabufAllocIfNeed(db, respDataLen) == 0, MMC_NEW_OBJECT_FAILED);
    void *dp = MFAccTcpApi::DatabufDataPtr(db);
    MMC_ASSERT_RETURN(dp != nullptr, MMC_NEW_OBJECT_FAILED);
    std::memcpy(dp, respData, respDataLen);
    MFAccTcpApi::DatabufSetDataSize(db, respDataLen);
    const int32_t r = MFAccTcpApi::LinkReplyToRequest(link_, &hdr_, responseCode, db);
    if (r != 0) {
        MFAccTcpApi::DatabufUnref(db);
    }
    return r;
}

uint32_t NetContextAcc::SeqNo() const
{
    return hdr_.seq_no;
}

int16_t NetContextAcc::OpCode() const
{
    return hdr_.result;
}

int16_t NetContextAcc::SrcRankId() const
{
    return 0;
}

uint32_t NetContextAcc::DataLen() const
{
    return static_cast<uint32_t>(body_.size());
}

void *NetContextAcc::Data() const
{
    return body_.empty() ? nullptr : const_cast<uint8_t *>(body_.data());
}

} // namespace mmc
} // namespace ock
