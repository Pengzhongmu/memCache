/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 */
#ifndef MMC_MF_ACC_API_H
#define MMC_MF_ACC_API_H

#include <memory>
#include "acc_capi_types.h"
#include "mmc_common_includes.h"

namespace ock {
namespace mmc {

class MFAccTcpApi {
public:
    static Result LoadLibrary(const std::string &libDirPath);

    static void DatabufUnref(AccDataBuffer *p);

    static AccTcpServer *ServerCreate();
    static void ServerDestroy(AccTcpServer *srv);
    static int32_t ServerLoadDynamicLib(AccTcpServer *srv, const char *dynLibPath);
    static int32_t ServerRegisterDecryptHandler(AccTcpServer *srv, AccDecryptFn fn);
    static int32_t ServerRegisterNewLink(AccTcpServer *srv, AccNewLinkFn cb, void *userData);
    static int32_t ServerRegisterNewRequest(AccTcpServer *srv, int16_t msgType, AccNewReqFn cb, void *userData);
    static int32_t ServerRegisterRequestSent(AccTcpServer *srv, int16_t msgType, AccReqSentFn cb, void *userData);
    static int32_t ServerRegisterLinkBroken(AccTcpServer *srv, AccLinkBrokenFn cb, void *userData);
    static int32_t ServerStart(AccTcpServer *srv, const AccTcpServerOptions *opt, const AccTlsOption *tls);
    static void ServerStop(AccTcpServer *srv);
    static int32_t ServerConnectPeer(AccTcpServer *srv, const char *peerIp, uint16_t port, const AccConnReq *req,
                                     uint32_t maxRetry, AccTcpLink **outLink);

    static void LinkRef(AccTcpLink *link);
    static void LinkUnref(AccTcpLink *link);
    static uint32_t LinkId(const AccTcpLink *link);
    static void LinkSetUpctx(AccTcpLink *link, uint64_t ctx);
    static uint64_t LinkGetUpctx(const AccTcpLink *link);
    static int32_t LinkNonblockSend(AccTcpLink *link, int16_t msgType, int16_t opCode, uint32_t seqNo,
                                    AccDataBuffer *data, AccDataBuffer *cbCtx);
    static int32_t LinkReplyToRequest(AccTcpLink *link, const AccMsgHeader *reqHdr, int16_t responseResult,
                                      AccDataBuffer *body);

    static AccDataBuffer *DatabufCreateAlloc(uint32_t memSize);
    static int32_t DatabufAllocIfNeed(AccDataBuffer *buf, uint32_t newSize);
    static void *DatabufDataPtr(AccDataBuffer *buf);
    static uint32_t DatabufDataLen(const AccDataBuffer *buf);
    static void DatabufSetDataSize(AccDataBuffer *buf, uint32_t size);

    static void TlsUtilCloseLib();
    static AccDecryptFn TlsUtilDefaultDecrypter();
    static AccDecryptFn TlsUtilLoadDecryptFunction(const char *decrypterLibPath);

private:
    static std::mutex gMutex;
    static bool gLoaded;
    static void *gHandle;
    static const char *gLibName;
};

using MmcAccDataBufPtr = std::shared_ptr<AccDataBuffer>;
MmcAccDataBufPtr MmcAccShareBuf(AccDataBuffer *raw);

} // namespace mmc
} // namespace ock

#endif
