/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 */
#ifndef MEM_FABRIC_MMC_NET_COMMON_ACC_H
#define MEM_FABRIC_MMC_NET_COMMON_ACC_H

#include <sstream>
#include "mf_acc_capi.h"
#include "mmc_common_includes.h"
#include "mmc_net_link_map.h"

namespace ock {
namespace mmc {

class NetLinkAcc;
class NetWaitHandler;
class NetContextStore;
class NetEngineAcc;

using NetWaitHandlerPtr = MmcRef<NetWaitHandler>;
using NetLinkAccPtr = MmcRef<NetLinkAcc>;
using NetContextStorePtr = MmcRef<NetContextStore>;
using NetEngineAccPtr = MmcRef<NetEngineAcc>;

using NetLinkMapAcc = NetLinkMap<NetLinkAccPtr>;
using NetLinkMapAccPtr = MmcRef<NetLinkMapAcc>;

constexpr int16_t MSG_TYPE_DATA = 0;
constexpr int16_t MSG_TYPE_CTRL = 1;

inline std::string MmcAccMsgHeaderToString(const mf_acc_msg_header_t &h)
{
    std::ostringstream oss;
    oss << "type: " << h.type << ", result: " << h.result << ", body_len: " << h.body_len << ", seq_no: " << h.seq_no
        << ", crc: " << h.crc;
    return oss.str();
}

union NetSeqNo {
    struct {
        uint32_t realSeq : 24;
        uint32_t version : 6;
        uint32_t fromFlat : 1;
        uint32_t isResp : 1;
    };
    uint32_t wholeSeq = 0;

    explicit NetSeqNo(uint32_t whole) : wholeSeq(whole) {}

    void SetValue(uint32_t flat, uint32_t ver, uint32_t seq);
    std::string ToString() const;
    bool IsResp() const;
};

inline void NetSeqNo::SetValue(uint32_t flat, uint32_t ver, uint32_t seq)
{
    fromFlat = flat;
    version = ver;
    realSeq = seq;
}

inline std::string NetSeqNo::ToString() const
{
    std::ostringstream oss;
    oss << "NetSeqNo info=[wholeSeq: " << wholeSeq << ", isResp: " << isResp << ", fromFlat: " << fromFlat
        << ", version: " << version << ", realSeq: " << realSeq << "]";
    return oss.str();
}

inline bool NetSeqNo::IsResp() const
{
    return isResp == 1L;
}
} // namespace mmc
} // namespace ock

#endif
