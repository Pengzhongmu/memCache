/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 */
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "mmc_net_engine_acc.h"

#include "mmc_msg_base.h"
#include "mmc_net_ctx_acc.h"
#include "mmc_net_ctx_store.h"
#include "mmc_net_link_acc.h"
#include "mmc_net_wait_handle.h"
#include "mmc_ptracer.h"

namespace ock {
namespace mmc {

constexpr int16_t kNetServerMagic = 3867;
constexpr int kNetPoolBase = 16;

/* mf_acc_server_options_t 经 C 传入时无 C++ 默认成员；须与 MF acc_def.h 中 AccTcpServerOptions 默认一致，否则 ValidateOptions 拒 0 */
constexpr uint16_t kAccKeepaliveIdleSec = 32;
constexpr uint16_t kAccKeepaliveProbeTimes = 7;
constexpr uint16_t kAccKeepaliveProbeIntervalSec = 2;

namespace {

std::string MmcMfLibDir()
{
    const char *e = std::getenv("MMC_MF_LIB_DIR");
    return e != nullptr ? std::string(e) : std::string();
}

void CopyTlsToMf(const mmc_tls_config &in, mf_acc_tls_options_t *out)
{
    std::memset(out, 0, sizeof(*out));
    out->enable_tls = in.tlsEnable ? 1 : 0;
    if (!in.tlsEnable) {
        return;
    }
    strncpy(out->package_path, in.packagePath, sizeof(out->package_path) - 1);
    strncpy(out->ca_path, in.caPath, sizeof(out->ca_path) - 1);
    strncpy(out->crl_path, in.crlPath, sizeof(out->crl_path) - 1);
    strncpy(out->cert_path, in.certPath, sizeof(out->cert_path) - 1);
    strncpy(out->key_path, in.keyPath, sizeof(out->key_path) - 1);
    strncpy(out->key_pass_path, in.keyPassPath, sizeof(out->key_pass_path) - 1);
    strncpy(out->decrypter_lib_path, in.decrypterLibPath, sizeof(out->decrypter_lib_path) - 1);
}

int32_t AccCbNewLink(const mf_acc_conn_req_t *req, mf_acc_link_t *link, void *ud)
{
    auto *self = static_cast<NetEngineAcc *>(ud);
    return static_cast<int32_t>(self->OnNewLink(req, link));
}

int32_t AccCbNewReq(const mf_acc_msg_header_t *hdr, const void *data, uint32_t data_len, mf_acc_link_t *link,
                    void *ud)
{
    auto *self = static_cast<NetEngineAcc *>(ud);
    MmcAccReqSnapshot snap;
    snap.hdr = *hdr;
    if (data_len > 0U && data != nullptr) {
        snap.body.assign(static_cast<const char *>(data), static_cast<const char *>(data) + data_len);
    }
    snap.link = link;
    return static_cast<int32_t>(self->HandleNeqRequestSnap(std::move(snap)));
}

int32_t AccCbReqSent(int32_t result, const mf_acc_msg_header_t *hdr, mf_acc_databuf_t *cb_ctx, void *ud)
{
    auto *self = static_cast<NetEngineAcc *>(ud);
    return static_cast<int32_t>(self->HandleMsgSent(result, hdr, cb_ctx));
}

int32_t AccCbLinkBroken(mf_acc_link_t *link, void *ud)
{
    auto *self = static_cast<NetEngineAcc *>(ud);
    return static_cast<int32_t>(self->OnLinkBroken(link));
}

static void TraceSendRecord(int16_t opCode, uint64_t diff)
{
    switch (opCode) {
        case ML_ALLOC_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_ALLOC, diff, 0);
            break;
        case ML_UPDATE_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_UPDATE, diff, 0);
            break;
        case ML_GET_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_GET, diff, 0);
            break;
        case ML_REMOVE_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_REMOVE, diff, 0);
            break;
        case ML_IS_EXIST_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_EXIST, diff, 0);
            break;
        case ML_QUERY_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_QUERY, diff, 0);
            break;
        case ML_BATCH_IS_EXIST_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_EXIST_BAT, diff, 0);
            break;
        case ML_BATCH_REMOVE_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_REMOVE_BAT, diff, 0);
            break;
        case ML_BATCH_GET_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_GET_BAT, diff, 0);
            break;
        case ML_BATCH_QUERY_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_QUERY_BAT, diff, 0);
            break;
        case ML_BATCH_ALLOC_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_ALLOC_BAT, diff, 0);
            break;
        case ML_BATCH_UPDATE_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_UPDATE_BAT, diff, 0);
            break;
        default:
            break;
    }
}

static void TraceSendWaitRecord(int16_t opCode, uint64_t diff)
{
    switch (opCode) {
        case ML_ALLOC_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_WAIT_ALLOC, diff, 0);
            break;
        case ML_UPDATE_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_WAIT_UPDATE, diff, 0);
            break;
        case ML_GET_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_WAIT_GET, diff, 0);
            break;
        case ML_REMOVE_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_WAIT_REMOVE, diff, 0);
            break;
        case ML_IS_EXIST_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_WAIT_EXIST, diff, 0);
            break;
        case ML_QUERY_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_WAIT_QUERY, diff, 0);
            break;
        case ML_BATCH_IS_EXIST_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_WAIT_EXIST_BAT, diff, 0);
            break;
        case ML_BATCH_REMOVE_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_WAIT_REMOVE_BAT, diff, 0);
            break;
        case ML_BATCH_GET_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_WAIT_GET_BAT, diff, 0);
            break;
        case ML_BATCH_QUERY_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_WAIT_QUERY_BAT, diff, 0);
            break;
        case ML_BATCH_ALLOC_REQ:
            TP_TRACE_RECORD(TP_ACC_SEND_WAIT_ALLOC_BAT, diff, 0);
            break;
        default:
            break;
    }
}

} // namespace

Result NetEngineAcc::Start(const NetEngineOptions &options)
{
    std::lock_guard<std::mutex> guard(mutex_);
    if (started_) {
        MMC_LOG_INFO("NetEngineAcc " << options.name << " already started");
        return MMC_OK;
    }

    MMC_RETURN_ERROR(VerifyOptions(options), "NetEngineAcc " << options.name << " option set error");

    MMC_RETURN_ERROR(Initialize(options), "NetEngineAcc " << options.name << " initialize error");

    if (options_.startListener && newLinkHandler_ == nullptr) {
        MMC_LOG_ERROR("No new link handler function registered, call 'RegisterNewLinkHandler' to register");
        return MMC_INVALID_PARAM;
    }
    if (!options_.startListener && newLinkHandler_ != nullptr) {
        MMC_LOG_ERROR("No need to register new link handler function for the engine without listener");
        return MMC_INVALID_PARAM;
    }

    auto ret = StartInner();
    if (ret != MMC_OK) {
        UnInitialize();
        MMC_LOG_ERROR("NetEngineAcc " << options.name << " start error");
        return ret;
    }

    threadPool_ = MmcMakeRef<MmcThreadPool>("net_pool", kNetPoolBase);
    if (threadPool_ == nullptr || threadPool_->Start() != MMC_OK) {
        StopInner();
        UnInitialize();
        MMC_LOG_ERROR("Failed to start thread pool");
        return MMC_ERROR;
    }

    started_ = true;
    return MMC_OK;
}

void NetEngineAcc::Stop()
{
    std::lock_guard<std::mutex> guard(mutex_);
    if (!started_) {
        MMC_LOG_WARN("NetEngineAcc has not been started");
        return;
    }
    if (threadPool_ != nullptr) {
        threadPool_->Destroy();
    }
    MMC_ASSERT(StopInner() == MMC_OK);

    UnInitialize();

    started_ = false;
}

Result NetEngineAcc::VerifyOptions(const NetEngineOptions &options)
{
    if (options.rankId == UINT16_MAX) {
        MMC_LOG_ERROR("verify NetEngineOptions failed, invalid rank id " << options.rankId);
        return MMC_INVALID_PARAM;
    }
    if (options.name.empty()) {
        MMC_LOG_ERROR("verify NetEngineOptions failed, empty name");
        return MMC_INVALID_PARAM;
    }

    if (options.startListener) {
        if (options.ip.empty()) {
            MMC_LOG_ERROR("verify NetEngineOptions failed, ip is empty");
            return MMC_INVALID_PARAM;
        }
        if (options.port <= N1024) {
            MMC_LOG_ERROR("verify NetEngineOptions failed, invalid port " << options.port);
            return MMC_INVALID_PARAM;
        }
    }

    if (options.threadCount > N1024 || options.threadCount == 0) {
        MMC_LOG_ERROR("verify NetEngineOptions failed, threadCount is too large, which should between 1~" << N1024);
        return MMC_INVALID_PARAM;
    }

    return MMC_OK;
}

Result NetEngineAcc::StartInner()
{
    mf_acc_server_options_t sopt{};
    std::memset(&sopt, 0, sizeof(sopt));
    sopt.magic = kNetServerMagic;
    sopt.version = static_cast<int16_t>(NetProtoVersion::VERSION_1);
    if (options_.startListener) {
        sopt.enable_listener = 1;
        strncpy(sopt.listen_ip, options_.ip.c_str(), sizeof(sopt.listen_ip) - 1);
        sopt.listen_port = options_.port;
    }
    sopt.worker_count = options_.threadCount;
    sopt.link_send_queue_size = UN32;
    sopt.keepalive_idle_time = kAccKeepaliveIdleSec;
    sopt.keepalive_probe_times = kAccKeepaliveProbeTimes;
    sopt.keepalive_probe_interval = kAccKeepaliveProbeIntervalSec;
    sopt.worker_poll_timeout_ms = 500;
    sopt.worker_start_cpu_id = -1;
    sopt.reuse_port = 1;
    sopt.max_world_size = 1024U;

    mf_acc_tls_options_t tls{};
    const mf_acc_tls_options_t *tlsPtr = nullptr;
    if (options_.tlsOption.tlsEnable) {
        CopyTlsToMf(options_.tlsOption, &tls);
        tlsPtr = &tls;
        MMC_VALIDATE_RETURN(MFAccTcpApi::ServerLoadDynamicLib(server_, options_.tlsOption.packagePath) == 0,
                            "Failed to load openssl dynamic library", MMC_ERROR);
        if (options_.tlsOption.keyPassPath[0] != '\0') {
            MMC_VALIDATE_RETURN(RegisterDecryptHandler(options_.tlsOption.decrypterLibPath) == MMC_OK,
                                "Failed to register decrypt handler", MMC_ERROR);
        }
    }

    const int32_t sr = MFAccTcpApi::ServerStart(server_, &sopt, tlsPtr);
    MMC_VALIDATE_RETURN(sr == 0, "Failed to start tcp server for NetEngine " << options_.name, MMC_ERROR);
    return MMC_OK;
}

Result NetEngineAcc::StopInner()
{
    if (server_ != nullptr) {
        MFAccTcpApi::ServerStop(server_);
    }
    MFAccTcpApi::TlsUtilCloseLib();
    return MMC_OK;
}

Result NetEngineAcc::Call(uint32_t targetId, int16_t opCode, const char *reqData, uint32_t reqDataLen, char **respData,
                         uint32_t &respDataLen, int32_t timeoutInSecond)
{
    uint64_t startTime = TP_CURRENT_TIME_NS;
    MMC_ASSERT_RETURN(started_, MMC_NOT_STARTED);
    MMC_ASSERT_RETURN(reqData != nullptr, MMC_INVALID_PARAM);
    MMC_ASSERT_RETURN(reqDataLen != 0, MMC_INVALID_PARAM);
    MMC_ASSERT_RETURN(respData != nullptr, MMC_INVALID_PARAM);
    MMC_ASSERT_RETURN(opCode != -1, MMC_INVALID_PARAM);

    NetLinkAccPtr link;
    auto result = peerLinkMap_->Find(targetId, link);
    if (!result || link == nullptr) {
        return MMC_LINK_NOT_FOUND;
    }

    mf_acc_databuf_t *dataBuf = MFAccTcpApi::DatabufCreateAlloc(reqDataLen);
    MMC_ASSERT_RETURN(dataBuf != nullptr, MMC_NEW_OBJECT_FAILED);
    MMC_ASSERT_RETURN(MFAccTcpApi::DatabufAllocIfNeed(dataBuf, reqDataLen) == 0, MMC_NEW_OBJECT_FAILED);
    void *dp = MFAccTcpApi::DatabufDataPtr(dataBuf);
    MMC_ASSERT_RETURN(dp != nullptr, MMC_NEW_OBJECT_FAILED);
    std::copy_n(reqData, reqDataLen, static_cast<char *>(dp));
    MFAccTcpApi::DatabufSetDataSize(dataBuf, reqDataLen);

    auto waiter = MmcMakeRef<NetWaitHandler>(ctxStore_);
    MMC_ASSERT_RETURN(waiter.Get() != nullptr, MMC_NEW_OBJECT_FAILED);
    MMC_ASSERT_RETURN(waiter->Initialize() == MMC_OK, MMC_ERROR);

    uint32_t seqNo = 0;
    result = ctxStore_->PutAndGetSeqNo<NetWaitHandler>(waiter.Get(), seqNo);
    MMC_ASSERT_RETURN(result == MMC_OK, result);
    MMC_ASSERT_RETURN(link->AccLink() != nullptr, MMC_ERROR);

    result = MFAccTcpApi::LinkNonblockSend(link->AccLink(), MSG_TYPE_DATA, opCode, seqNo, dataBuf, nullptr);
    if (result != MMC_OK) {
        MFAccTcpApi::DatabufUnref(dataBuf);
        ctxStore_->RemoveSeqNo<NetWaitHandler>(seqNo);
        MMC_LOG_ERROR("Failed to send data to service " << targetId);
        return result;
    }

    uint64_t waitStartTime = TP_CURRENT_TIME_NS;
    result = waiter->TimedWait(timeoutInSecond);
    TraceSendWaitRecord(opCode, TP_CURRENT_TIME_NS - waitStartTime);
    if (result == MMC_TIMEOUT) {
        ctxStore_->RemoveSeqNo<NetWaitHandler>(seqNo);
        MMC_LOG_WARN("Peer " << targetId << " doesn't response within " << timeoutInSecond << " seconds");
        return result;
    }

    const MmcAccDataBufPtr &data = waiter->Data();
    MMC_ASSERT_RETURN(data.get() != nullptr, MMC_ERROR);

    const uint32_t dlen = MFAccTcpApi::DatabufDataLen(data.get());
    if (*respData == nullptr) {
        *respData = static_cast<char *>(malloc(dlen));
        if (*respData == nullptr) {
            MMC_LOG_WARN("Failed to malloc resp date length:" << dlen);
            return MMC_MALLOC_FAILED;
        }
    }
    std::copy_n(static_cast<const char *>(MFAccTcpApi::DatabufDataPtr(data.get())), dlen, *respData);
    respDataLen = dlen;
    TraceSendRecord(opCode, TP_CURRENT_TIME_NS - startTime);
    return result;
}

Result NetEngineAcc::Send(uint32_t peerId, const char *reqData, uint32_t reqDataLen, int32_t timeoutInSecond)
{
    MMC_ASSERT_RETURN(started_, MMC_NOT_STARTED);
    MMC_ASSERT_RETURN(reqData != nullptr, MMC_INVALID_PARAM);
    MMC_ASSERT_RETURN(reqDataLen != 0, MMC_INVALID_PARAM);
    (void)peerId;
    (void)timeoutInSecond;
    return MMC_OK;
}

NetEngineAcc::~NetEngineAcc()
{
    Stop();
}

Result NetEngineAcc::Initialize(const NetEngineOptions &options)
{
    if (inited_) {
        MMC_LOG_INFO("NetEngine [" << options.name << "] already initialized");
        return MMC_OK;
    }

    MMC_LOG_DEBUG("Start to init NetEngine " << options.name);

    MMC_RETURN_ERROR(MFAccTcpApi::LoadLibrary(MmcMfLibDir()), "Failed to dlopen libacc_tcp_net.so (set MMC_MF_LIB_DIR)");

    NetLinkMapAccPtr tmpLinkMap = MmcMakeRef<NetLinkMapAcc>();
    MMC_ASSERT_RETURN(tmpLinkMap != nullptr, MMC_NEW_OBJECT_FAILED);

    NetContextStorePtr tmpCtxStore = MmcMakeRef<NetContextStore>(UN65536);
    MMC_ASSERT_RETURN(tmpCtxStore != nullptr, MMC_NEW_OBJECT_FAILED);
    auto result = tmpCtxStore->Initialize();
    MMC_RETURN_ERROR(result, "Failed to initialize ctx store for communication seq number");

    server_ = MFAccTcpApi::ServerCreate();
    MMC_ASSERT_RETURN(server_ != nullptr, MMC_NEW_OBJECT_FAILED);

    options_ = options;
    MMC_RETURN_ERROR(RegisterTcpServerHandler(), "NetEngineAcc " << options_.name << " register handler error");
    peerLinkMap_ = tmpLinkMap;
    ctxStore_ = tmpCtxStore;

    inited_ = true;
    return MMC_OK;
}

void NetEngineAcc::UnInitialize()
{
    if (!inited_) {
        MMC_LOG_DEBUG("NetEngine [" << options_.name << "] has not been initialized");
        return;
    }

    if (ctxStore_ != nullptr) {
        ctxStore_->UnInitialize();
        ctxStore_ = nullptr;
    }

    if (server_ != nullptr) {
        MFAccTcpApi::ServerStop(server_);
        MFAccTcpApi::ServerDestroy(server_);
        server_ = nullptr;
    }

    if (peerLinkMap_ != nullptr) {
        peerLinkMap_->Clear();
    }

    inited_ = false;
}

Result NetEngineAcc::RegisterTcpServerHandler()
{
    MMC_ASSERT_RETURN(server_ != nullptr, MMC_NOT_INITIALIZED);

    if (options_.startListener) {
        MMC_VALIDATE_RETURN(MFAccTcpApi::ServerRegisterNewLink(server_, AccCbNewLink, this) == 0,
                            "register new link failed", MMC_ERROR);
    } else {
        MFAccTcpApi::ServerRegisterNewLink(server_, nullptr, nullptr);
    }

    MMC_VALIDATE_RETURN(MFAccTcpApi::ServerRegisterNewRequest(server_, MSG_TYPE_DATA, AccCbNewReq, this) == 0,
                        "register new request failed", MMC_ERROR);
    MMC_VALIDATE_RETURN(MFAccTcpApi::ServerRegisterRequestSent(server_, MSG_TYPE_DATA, AccCbReqSent, this) == 0,
                        "register request sent failed", MMC_ERROR);
    MMC_VALIDATE_RETURN(MFAccTcpApi::ServerRegisterLinkBroken(server_, AccCbLinkBroken, this) == 0,
                        "register link broken failed", MMC_ERROR);
    return MMC_OK;
}

Result NetEngineAcc::OnNewLink(const mf_acc_conn_req_t *req, mf_acc_link_t *link)
{
    MMC_ASSERT_RETURN(link != nullptr, MMC_INVALID_PARAM);
    MMC_ASSERT_RETURN(req != nullptr, MMC_INVALID_PARAM);

    const auto peerId = static_cast<uint32_t>(req->rank_id);
    MFAccTcpApi::LinkSetUpctx(link, static_cast<uint64_t>(peerId));

    auto newLinkAcc = MmcMakeRef<NetLinkAcc>(static_cast<int32_t>(peerId), link, false);
    MMC_ASSERT_RETURN(newLinkAcc != nullptr, MMC_NEW_OBJECT_FAILED);
    MMC_LOG_DEBUG("NEW Link");

    peerLinkMap_->Add(peerId, newLinkAcc);
    MMC_LOG_INFO("HandleNewLink with peer rankId: " << req->rank_id);
    if (newLinkHandler_ != nullptr) {
        (void)newLinkHandler_(newLinkAcc.Get());
    }
    return MMC_OK;
}

Result NetEngineAcc::HandleNeqRequestSnap(MmcAccReqSnapshot snap)
{
    MMC_LOG_DEBUG("HandleNeqRequest Header " << MmcAccMsgHeaderToString(snap.hdr));
    const int16_t opCode = snap.hdr.result;
    MMC_ASSERT_RETURN(opCode < gHandlerSize, MMC_NET_REQ_HANDLE_NO_FOUND);
    if (reqReceivedHandlers_[opCode] == nullptr) {
        MMC_VALIDATE_RETURN(HandleAllRequests4Response(snap) == MMC_OK, "HandleAllRequests4Response failed",
                            MMC_ERROR);
    }

    mf_acc_link_t *lnk = snap.link;
    snap.link = nullptr;
    const uint32_t seqForLog = snap.hdr.seq_no;
    auto asynCtxPtr = MmcMakeRef<NetContextAcc>(snap.hdr, std::move(snap.body), lnk);
    if (asynCtxPtr.Get() == nullptr) {
        if (lnk != nullptr) {
            MFAccTcpApi::LinkUnref(lnk);
        }
        MMC_LOG_ERROR("req: " << seqForLog << " alloc ctx failed. op:" << opCode);
        return MMC_ERROR;
    }
    NetContextPtr ctxBase = Convert<NetContextAcc, NetContext>(asynCtxPtr);
    auto future = threadPool_->Enqueue(
        [&](int16_t opc, NetContextPtr contextPtrL) { return reqReceivedHandlers_[opc](contextPtrL); }, opCode,
        ctxBase);
    if (!future.valid()) {
        MMC_LOG_ERROR("req: " << seqForLog << " add thread pool failed. op:" << opCode);
        return MMC_ERROR;
    }
    return MMC_OK;
}

Result NetEngineAcc::HandleMsgSent(int32_t result, const mf_acc_msg_header_t *hdr, mf_acc_databuf_t *cb_ctx)
{
    (void)result;
    (void)hdr;
    (void)cb_ctx;
    return MMC_OK;
}

Result NetEngineAcc::OnLinkBroken(mf_acc_link_t *link)
{
    MMC_ASSERT_RETURN(link != nullptr, MMC_INVALID_PARAM);

    const auto peerId = static_cast<uint32_t>(MFAccTcpApi::LinkGetUpctx(link));

    MmcRef<NetLinkAcc> linkAcc = nullptr;
    peerLinkMap_->Find(peerId, linkAcc);

    if (linkBrokenHandler_ != nullptr && linkAcc.Get() != nullptr && linkAcc->AccLink() != nullptr) {
        if (MFAccTcpApi::LinkId(linkAcc->AccLink()) == MFAccTcpApi::LinkId(link)) {
            peerLinkMap_->Remove(peerId);
            MMC_RETURN_ERROR(linkBrokenHandler_(linkAcc.Get()), "Failed to remove link with id " << peerId);
        }
        MMC_LOG_WARN("Old linkId: " << MFAccTcpApi::LinkId(linkAcc->AccLink()) << ", rankId: " << peerId);
    }
    return MMC_OK;
}

Result NetEngineAcc::ConnectToPeer(uint32_t peerId, const std::string &peerIp, uint16_t port, NetLinkPtr &newLink,
                                   bool isForce)
{
    MMC_ASSERT_RETURN(started_, MMC_NOT_STARTED);
    MMC_ASSERT_RETURN(!peerIp.empty(), MMC_INVALID_PARAM);
    MMC_ASSERT_RETURN(port != 0, MMC_INVALID_PARAM);

    mf_acc_conn_req_t connReq{};
    std::memset(&connReq, 0, sizeof(connReq));
    connReq.rank_id = peerId;
    connReq.version = static_cast<int16_t>(NetProtoVersion::VERSION_1);
    connReq.magic = kNetServerMagic;

    NetLinkAccPtr linkAcc;
    std::lock_guard<std::mutex> guard(connectMutex_);
    bool found = peerLinkMap_->Find(peerId, linkAcc);
    if (found) {
        if (!isForce) {
            MMC_LOG_INFO("The link to peer " << peerId << " already exists");
            return MMC_OK;
        }
        peerLinkMap_->Remove(peerId);
    }

    MMC_LOG_DEBUG("Connecting to " << peerIp << ":" << port << "");

    mf_acc_link_t *realLink = nullptr;
    const int32_t cr =
        MFAccTcpApi::ServerConnectPeer(server_, peerIp.c_str(), port, &connReq, 30U, &realLink);
    if (cr != 0 || realLink == nullptr) {
        MMC_LOG_ERROR("Failed to connection to peerId: " << peerId << ", peerIpPort: " << peerIp << ":" << port);
        return MMC_ERROR;
    }
    MFAccTcpApi::LinkSetUpctx(realLink, static_cast<uint64_t>(peerId));

    linkAcc = MmcMakeRef<NetLinkAcc>(static_cast<int32_t>(peerId), realLink, true);
    MMC_ASSERT_RETURN(linkAcc != nullptr, MMC_NEW_OBJECT_FAILED);
    peerLinkMap_->Add(peerId, linkAcc);

    newLink = linkAcc.Get();
    newLink->UpCtx(peerId);

    return MMC_OK;
}

Result NetEngineAcc::HandleAllRequests4Response(const MmcAccReqSnapshot &snap)
{
    MMC_LOG_DEBUG("Get request with seqNo " << snap.hdr.seq_no);
    NetWaitHandler *out = nullptr;
    auto result = ctxStore_->GetSeqNoAndRemove<NetWaitHandler>(snap.hdr.seq_no, out, false);
    MMC_ASSERT_RETURN(out != nullptr, MMC_ERROR);
    if (result != MMC_OK) {
        if (out != nullptr) {
            out->DecreaseRef();
        }
        MMC_LOG_WARN("Failed to get waiter from ctx store with seqNo " << snap.hdr.seq_no << ", probably timeout");
        return MMC_OK;
    }

    NetWaitHandlerPtr waiter = out;
    out->DecreaseRef();

    mf_acc_databuf_t *dbAlloc = MFAccTcpApi::DatabufCreateAlloc(snap.body.size());
    MMC_ASSERT_RETURN(dbAlloc != nullptr, MMC_NEW_OBJECT_FAILED);
    MMC_ASSERT_RETURN(MFAccTcpApi::DatabufAllocIfNeed(dbAlloc, static_cast<uint32_t>(snap.body.size())) == 0,
                     MMC_NEW_OBJECT_FAILED);
    if (!snap.body.empty()) {
        void *wptr = MFAccTcpApi::DatabufDataPtr(dbAlloc);
        MMC_ASSERT_RETURN(wptr != nullptr, MMC_ERROR);
        std::copy_n(reinterpret_cast<const char *>(snap.body.data()), snap.body.size(), static_cast<char *>(wptr));
    }
    MFAccTcpApi::DatabufSetDataSize(dbAlloc, static_cast<uint32_t>(snap.body.size()));

    MmcAccDataBufPtr dbShared = MmcAccShareBuf(dbAlloc);

    result = waiter->Notify(snap.hdr.result, dbShared);
    if (result == MMC_ALREADY_NOTIFIED) {
        MMC_LOG_WARN("Already notify wait handler for seqNo " << snap.hdr.seq_no);
        return MMC_OK;
    }

    return MMC_OK;
}

Result NetEngineAcc::RegisterDecryptHandler(const std::string &decryptLibPath)
{
    if (decryptLibPath.empty()) {
        MMC_LOG_WARN("No decrypter provided, using default decrypter handler");
        MMC_VALIDATE_RETURN(MFAccTcpApi::ServerRegisterDecryptHandler(server_, MFAccTcpApi::TlsUtilDefaultDecrypter()) ==
                                0,
                            "register default decrypt handler failed", MMC_ERROR);
        return MMC_OK;
    }

    const mf_acc_decrypt_fn decrypter = MFAccTcpApi::TlsUtilLoadDecryptFunction(decryptLibPath.c_str());
    MMC_VALIDATE_RETURN(decrypter != nullptr, "failed to load customized decrypt function", MMC_ERROR);
    MMC_VALIDATE_RETURN(MFAccTcpApi::ServerRegisterDecryptHandler(server_, decrypter) == 0,
                        "register decrypt handler failed", MMC_ERROR);
    return MMC_OK;
}

} // namespace mmc
} // namespace ock
