/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 */
#ifndef MMC_MF_ACC_API_H
#define MMC_MF_ACC_API_H

#include <memory>
#include "mf_acc_capi.h"
#include "mmc_common_includes.h"

namespace ock {
namespace mmc {

class MFAccTcpApi {
public:
    static Result LoadLibrary(const std::string &libDirPath);

    static void DatabufUnref(mf_acc_databuf_t *p);

    static mf_acc_server_t *ServerCreate();
    static void ServerDestroy(mf_acc_server_t *srv);
    static int32_t ServerLoadDynamicLib(mf_acc_server_t *srv, const char *dynLibPath);
    static int32_t ServerRegisterDecryptHandler(mf_acc_server_t *srv, mf_acc_decrypt_fn fn);
    static int32_t ServerRegisterNewLink(mf_acc_server_t *srv, mf_acc_new_link_cb cb, void *userData);
    static int32_t ServerRegisterNewRequest(mf_acc_server_t *srv, int16_t msgType, mf_acc_new_req_cb cb,
                                            void *userData);
    static int32_t ServerRegisterRequestSent(mf_acc_server_t *srv, int16_t msgType, mf_acc_req_sent_cb cb,
                                             void *userData);
    static int32_t ServerRegisterLinkBroken(mf_acc_server_t *srv, mf_acc_link_broken_cb cb, void *userData);
    static int32_t ServerStart(mf_acc_server_t *srv, const mf_acc_server_options_t *opt,
                               const mf_acc_tls_options_t *tls);
    static void ServerStop(mf_acc_server_t *srv);
    static int32_t ServerConnectPeer(mf_acc_server_t *srv, const char *peerIp, uint16_t port,
                                     const mf_acc_conn_req_t *req, uint32_t maxRetry, mf_acc_link_t **outLink);

    static void LinkRef(mf_acc_link_t *link);
    static void LinkUnref(mf_acc_link_t *link);
    static uint32_t LinkId(const mf_acc_link_t *link);
    static void LinkSetUpctx(mf_acc_link_t *link, uint64_t ctx);
    static uint64_t LinkGetUpctx(const mf_acc_link_t *link);
    static int32_t LinkNonblockSend(mf_acc_link_t *link, int16_t msgType, int16_t opCode, uint32_t seqNo,
                                    mf_acc_databuf_t *data, mf_acc_databuf_t *cbCtx);
    static int32_t LinkReplyToRequest(mf_acc_link_t *link, const mf_acc_msg_header_t *reqHdr, int16_t responseResult,
                                      mf_acc_databuf_t *body);

    static mf_acc_databuf_t *DatabufCreateAlloc(uint32_t memSize);
    static mf_acc_databuf_t *DatabufCreateView(const void *data, uint32_t size);
    static int32_t DatabufAllocIfNeed(mf_acc_databuf_t *buf, uint32_t newSize);
    static void *DatabufDataPtr(mf_acc_databuf_t *buf);
    static uint32_t DatabufDataLen(const mf_acc_databuf_t *buf);
    static void DatabufSetDataSize(mf_acc_databuf_t *buf, uint32_t size);

    static void TlsUtilCloseLib();
    static mf_acc_decrypt_fn TlsUtilDefaultDecrypter();
    static mf_acc_decrypt_fn TlsUtilLoadDecryptFunction(const char *decrypterLibPath);

private:
    static std::mutex gMutex;
    static bool gLoaded;
    static void *gHandle;
    static const char *gLibName;
};

using MmcAccDataBufPtr = std::shared_ptr<mf_acc_databuf_t>;
MmcAccDataBufPtr MmcAccShareBuf(mf_acc_databuf_t *raw);

} // namespace mmc
} // namespace ock

#endif
