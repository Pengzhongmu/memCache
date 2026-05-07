/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 */
#ifndef MEM_FABRIC_MMC_NET_ENGINE_ACC_LINKS_H
#define MEM_FABRIC_MMC_NET_ENGINE_ACC_LINKS_H

#include <vector>
#include "mmc_net_engine.h"
#include "mmc_net_common_acc.h"
#include "mmc_thread_pool.h"
#include "mmc_net_ctx_store.h"
#include "mmc_mf_acc_api.h"

namespace ock {
namespace mmc {

struct MmcAccReqSnapshot {
    mf_acc_msg_header_t hdr{};
    std::vector<uint8_t> body;
    mf_acc_link_t *link = nullptr;
};

class NetEngineAcc final : public NetEngine {
public:
    ~NetEngineAcc() override;

    Result Start(const NetEngineOptions &options) override;
    void Stop() override;

    Result ConnectToPeer(uint32_t peerId, const std::string &peerIp, uint16_t port, NetLinkPtr &newLink,
                         bool isForce) override;

    Result Call(uint32_t targetId, int16_t opCode, const char *reqData, uint32_t reqDataLen, char **respData,
                uint32_t &respDataLen, int32_t timeoutInSecond) override;

    Result Send(uint32_t peerId, const char *reqData, uint32_t reqDataLen, int32_t timeoutInSecond) override;

    /** mf_acc_tcp C callbacks call into these entry points. */
    Result OnNewLink(const mf_acc_conn_req_t *req, mf_acc_link_t *link);
    Result HandleNeqRequestSnap(MmcAccReqSnapshot snap);
    Result HandleMsgSent(int32_t result, const mf_acc_msg_header_t *hdr, mf_acc_databuf_t *cbCtx);
    Result OnLinkBroken(mf_acc_link_t *link);

private:
    static Result VerifyOptions(const NetEngineOptions &options);
    Result Initialize(const NetEngineOptions &options);
    void UnInitialize();
    Result StartInner();
    Result StopInner();

    Result RegisterTcpServerHandler();
    Result HandleAllRequests4Response(const MmcAccReqSnapshot &snap);

    Result RegisterDecryptHandler(const std::string &decryptLibPath);

    mf_acc_server_t *server_ = nullptr;
    NetLinkMapAccPtr peerLinkMap_;
    NetContextStorePtr ctxStore_;

    NetEngineOptions options_{};
    bool started_ = false;
    bool inited_ = false;
    std::mutex connectMutex_;
    int32_t timeoutInSecond_ = 0;
    MmcThreadPoolPtr threadPool_;
};
} // namespace mmc
} // namespace ock

#endif
