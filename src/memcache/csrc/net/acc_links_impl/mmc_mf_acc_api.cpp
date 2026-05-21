/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 */
#include <cstdlib>
#include <dlfcn.h>
#include "mmc_mf_acc_api.h"
#include "mmc_functions.h"

namespace ock {
namespace mmc {

std::mutex MFAccTcpApi::gMutex;
bool MFAccTcpApi::gLoaded = false;
void *MFAccTcpApi::gHandle = nullptr;
const char *MFAccTcpApi::gLibName = "libacc_tcp_net.so";

static AccTcpServer *(*g_acc_tcp_server_create)(void) = nullptr;
static void (*g_acc_tcp_server_destroy)(AccTcpServer *) = nullptr;
static int32_t (*g_acc_tcp_server_load_dynamic_lib)(AccTcpServer *, const char *) = nullptr;
static int32_t (*g_acc_tcp_server_register_decrypt_handler)(AccTcpServer *, AccDecryptFn) = nullptr;
static int32_t (*g_acc_tcp_server_register_new_link)(AccTcpServer *, AccNewLinkFn, void *) = nullptr;
static int32_t (*g_acc_tcp_server_register_new_request)(AccTcpServer *, int16_t, AccNewReqFn, void *) = nullptr;
static int32_t (*g_acc_tcp_server_register_request_sent)(AccTcpServer *, int16_t, AccReqSentFn, void *) = nullptr;
static int32_t (*g_acc_tcp_server_register_link_broken)(AccTcpServer *, AccLinkBrokenFn, void *) = nullptr;
static int32_t (*g_acc_tcp_server_start)(AccTcpServer *, const AccTcpServerOptions *, const AccTlsOption *) = nullptr;
static void (*g_acc_tcp_server_stop)(AccTcpServer *) = nullptr;
static int32_t (*g_acc_tcp_server_connect_peer)(AccTcpServer *, const char *, uint16_t, const AccConnReq *, uint32_t,
                                                AccTcpLink **) = nullptr;
static void (*g_acc_tcp_link_ref)(AccTcpLink *) = nullptr;
static void (*g_acc_tcp_link_unref)(AccTcpLink *) = nullptr;
static uint32_t (*g_acc_tcp_link_id)(const AccTcpLink *) = nullptr;
static void (*g_acc_tcp_link_set_upctx)(AccTcpLink *, uint64_t) = nullptr;
static uint64_t (*g_acc_tcp_link_get_upctx)(const AccTcpLink *) = nullptr;
static int32_t (*g_acc_tcp_link_nonblock_send)(AccTcpLink *, int16_t, int16_t, uint32_t, AccDataBuffer *,
                                               AccDataBuffer *) = nullptr;
static int32_t (*g_acc_tcp_link_reply_to_request)(AccTcpLink *, const AccMsgHeader *, int16_t, AccDataBuffer *) =
    nullptr;
static AccDataBuffer *(*g_acc_databuf_create_alloc)(uint32_t) = nullptr;
static void (*g_acc_databuf_unref)(AccDataBuffer *) = nullptr;
static int32_t (*g_acc_databuf_alloc_if_need)(AccDataBuffer *, uint32_t) = nullptr;
static void *(*g_acc_databuf_data_ptr)(AccDataBuffer *) = nullptr;
static uint32_t (*g_acc_databuf_data_len)(const AccDataBuffer *) = nullptr;
static void (*g_acc_databuf_set_data_size)(AccDataBuffer *, uint32_t) = nullptr;
static void (*g_acc_tls_util_close_lib)(void) = nullptr;
static AccDecryptFn (*g_acc_tls_util_default_decrypter)(void) = nullptr;
static AccDecryptFn (*g_acc_tls_util_load_decrypt_function)(const char *) = nullptr;

void MFAccTcpApi::DatabufUnref(AccDataBuffer *p)
{
    if (p != nullptr && g_acc_databuf_unref != nullptr) {
        g_acc_databuf_unref(p);
    }
}

MmcAccDataBufPtr MmcAccShareBuf(AccDataBuffer *raw)
{
    return MmcAccDataBufPtr(raw, [](AccDataBuffer *p) { MFAccTcpApi::DatabufUnref(p); });
}

Result MFAccTcpApi::LoadLibrary(const std::string &libDirPath)
{
    std::lock_guard<std::mutex> guard(gMutex);
    if (gLoaded) {
        return MMC_OK;
    }
    std::string realPath;
#ifdef UT_ENABLED
    bool openedFile = false;
    if (!libDirPath.empty()) {
        auto ret = Func::LibraryRealPath(libDirPath, std::string(gLibName), realPath);
        if (ret == MMC_OK) {
            gHandle = dlopen(realPath.c_str(), RTLD_NOW);
            openedFile = gHandle != nullptr;
        } else {
            MMC_LOG_WARN(libDirPath << " get acc lib path failed in UT, ret: " << ret << ", try dlopen(nullptr)");
        }
    }
    if (!openedFile) {
        const char *envDir = std::getenv("MMC_MF_LIB_DIR");
        if (envDir != nullptr && envDir[0] != '\0') {
            auto ret = Func::LibraryRealPath(std::string(envDir), std::string(gLibName), realPath);
            if (ret == MMC_OK) {
                gHandle = dlopen(realPath.c_str(), RTLD_NOW);
                openedFile = gHandle != nullptr;
            } else {
                MMC_LOG_WARN("MMC_MF_LIB_DIR acc lib path failed in UT, ret: " << ret << ", try dlopen(nullptr)");
            }
        }
    }
    if (!openedFile) {
        gHandle = dlopen(nullptr, RTLD_NOW);
    }
#else
    if (!libDirPath.empty()) {
        auto ret = Func::LibraryRealPath(libDirPath, std::string(gLibName), realPath);
        if (ret != MMC_OK) {
            MMC_LOG_ERROR(libDirPath << " get acc lib path failed, ret: " << ret);
            return MMC_ERROR;
        }
    } else {
        const char *envDir = std::getenv("MMC_MF_LIB_DIR");
        if (envDir != nullptr && envDir[0] != '\0') {
            auto ret = Func::LibraryRealPath(std::string(envDir), std::string(gLibName), realPath);
            if (ret != MMC_OK) {
                MMC_LOG_ERROR("MMC_MF_LIB_DIR acc lib path failed, ret: " << ret);
                return MMC_ERROR;
            }
        } else {
            realPath = std::string(gLibName);
        }
    }
    gHandle = dlopen(realPath.c_str(), RTLD_NOW);
#endif
    if (gHandle == nullptr) {
        MMC_LOG_ERROR("open acc library failed: " << dlerror());
        return MMC_ERROR;
    }

    DL_LOAD_SYM(g_acc_tcp_server_create, decltype(g_acc_tcp_server_create), gHandle, "acc_tcp_server_create");
    DL_LOAD_SYM(g_acc_tcp_server_destroy, decltype(g_acc_tcp_server_destroy), gHandle, "acc_tcp_server_destroy");
    DL_LOAD_SYM(g_acc_tcp_server_load_dynamic_lib, decltype(g_acc_tcp_server_load_dynamic_lib), gHandle,
                "acc_tcp_server_load_dynamic_lib");
    DL_LOAD_SYM(g_acc_tcp_server_register_decrypt_handler, decltype(g_acc_tcp_server_register_decrypt_handler),
                gHandle, "acc_tcp_server_register_decrypt_handler");
    DL_LOAD_SYM(g_acc_tcp_server_register_new_link, decltype(g_acc_tcp_server_register_new_link), gHandle,
                "acc_tcp_server_register_new_link");
    DL_LOAD_SYM(g_acc_tcp_server_register_new_request, decltype(g_acc_tcp_server_register_new_request), gHandle,
                "acc_tcp_server_register_new_request");
    DL_LOAD_SYM(g_acc_tcp_server_register_request_sent, decltype(g_acc_tcp_server_register_request_sent), gHandle,
                "acc_tcp_server_register_request_sent");
    DL_LOAD_SYM(g_acc_tcp_server_register_link_broken, decltype(g_acc_tcp_server_register_link_broken), gHandle,
                "acc_tcp_server_register_link_broken");
    DL_LOAD_SYM(g_acc_tcp_server_start, decltype(g_acc_tcp_server_start), gHandle, "acc_tcp_server_start");
    DL_LOAD_SYM(g_acc_tcp_server_stop, decltype(g_acc_tcp_server_stop), gHandle, "acc_tcp_server_stop");
    DL_LOAD_SYM(g_acc_tcp_server_connect_peer, decltype(g_acc_tcp_server_connect_peer), gHandle,
                "acc_tcp_server_connect_peer");
    DL_LOAD_SYM(g_acc_tcp_link_ref, decltype(g_acc_tcp_link_ref), gHandle, "acc_tcp_link_ref");
    DL_LOAD_SYM(g_acc_tcp_link_unref, decltype(g_acc_tcp_link_unref), gHandle, "acc_tcp_link_unref");
    DL_LOAD_SYM(g_acc_tcp_link_id, decltype(g_acc_tcp_link_id), gHandle, "acc_tcp_link_id");
    DL_LOAD_SYM(g_acc_tcp_link_set_upctx, decltype(g_acc_tcp_link_set_upctx), gHandle, "acc_tcp_link_set_upctx");
    DL_LOAD_SYM(g_acc_tcp_link_get_upctx, decltype(g_acc_tcp_link_get_upctx), gHandle, "acc_tcp_link_get_upctx");
    DL_LOAD_SYM(g_acc_tcp_link_nonblock_send, decltype(g_acc_tcp_link_nonblock_send), gHandle,
                "acc_tcp_link_nonblock_send");
    DL_LOAD_SYM(g_acc_tcp_link_reply_to_request, decltype(g_acc_tcp_link_reply_to_request), gHandle,
                "acc_tcp_link_reply_to_request");
    DL_LOAD_SYM(g_acc_databuf_create_alloc, decltype(g_acc_databuf_create_alloc), gHandle, "acc_databuf_create_alloc");
    DL_LOAD_SYM(g_acc_databuf_unref, decltype(g_acc_databuf_unref), gHandle, "acc_databuf_unref");
    DL_LOAD_SYM(g_acc_databuf_alloc_if_need, decltype(g_acc_databuf_alloc_if_need), gHandle,
                "acc_databuf_alloc_if_need");
    DL_LOAD_SYM(g_acc_databuf_data_ptr, decltype(g_acc_databuf_data_ptr), gHandle, "acc_databuf_data_ptr");
    DL_LOAD_SYM(g_acc_databuf_data_len, decltype(g_acc_databuf_data_len), gHandle, "acc_databuf_data_len");
    DL_LOAD_SYM(g_acc_databuf_set_data_size, decltype(g_acc_databuf_set_data_size), gHandle,
                "acc_databuf_set_data_size");
    DL_LOAD_SYM(g_acc_tls_util_close_lib, decltype(g_acc_tls_util_close_lib), gHandle, "acc_tls_util_close_lib");
    DL_LOAD_SYM(g_acc_tls_util_default_decrypter, decltype(g_acc_tls_util_default_decrypter), gHandle,
                "acc_tls_util_default_decrypter");
    DL_LOAD_SYM(g_acc_tls_util_load_decrypt_function, decltype(g_acc_tls_util_load_decrypt_function), gHandle,
                "acc_tls_util_load_decrypt_function");

    gLoaded = true;
    return MMC_OK;
}

AccTcpServer *MFAccTcpApi::ServerCreate()
{
    return g_acc_tcp_server_create();
}
void MFAccTcpApi::ServerDestroy(AccTcpServer *srv)
{
    g_acc_tcp_server_destroy(srv);
}
int32_t MFAccTcpApi::ServerLoadDynamicLib(AccTcpServer *srv, const char *dynLibPath)
{
    return g_acc_tcp_server_load_dynamic_lib(srv, dynLibPath);
}
int32_t MFAccTcpApi::ServerRegisterDecryptHandler(AccTcpServer *srv, AccDecryptFn fn)
{
    return g_acc_tcp_server_register_decrypt_handler(srv, fn);
}
int32_t MFAccTcpApi::ServerRegisterNewLink(AccTcpServer *srv, AccNewLinkFn cb, void *userData)
{
    return g_acc_tcp_server_register_new_link(srv, cb, userData);
}
int32_t MFAccTcpApi::ServerRegisterNewRequest(AccTcpServer *srv, int16_t msgType, AccNewReqFn cb, void *userData)
{
    return g_acc_tcp_server_register_new_request(srv, msgType, cb, userData);
}
int32_t MFAccTcpApi::ServerRegisterRequestSent(AccTcpServer *srv, int16_t msgType, AccReqSentFn cb, void *userData)
{
    return g_acc_tcp_server_register_request_sent(srv, msgType, cb, userData);
}
int32_t MFAccTcpApi::ServerRegisterLinkBroken(AccTcpServer *srv, AccLinkBrokenFn cb, void *userData)
{
    return g_acc_tcp_server_register_link_broken(srv, cb, userData);
}
int32_t MFAccTcpApi::ServerStart(AccTcpServer *srv, const AccTcpServerOptions *opt, const AccTlsOption *tls)
{
    return g_acc_tcp_server_start(srv, opt, tls);
}
void MFAccTcpApi::ServerStop(AccTcpServer *srv)
{
    g_acc_tcp_server_stop(srv);
}
int32_t MFAccTcpApi::ServerConnectPeer(AccTcpServer *srv, const char *peerIp, uint16_t port, const AccConnReq *req,
                                       uint32_t maxRetry, AccTcpLink **outLink)
{
    return g_acc_tcp_server_connect_peer(srv, peerIp, port, req, maxRetry, outLink);
}
void MFAccTcpApi::LinkRef(AccTcpLink *link)
{
    g_acc_tcp_link_ref(link);
}
void MFAccTcpApi::LinkUnref(AccTcpLink *link)
{
    g_acc_tcp_link_unref(link);
}
uint32_t MFAccTcpApi::LinkId(const AccTcpLink *link)
{
    return g_acc_tcp_link_id(link);
}
void MFAccTcpApi::LinkSetUpctx(AccTcpLink *link, uint64_t ctx)
{
    g_acc_tcp_link_set_upctx(link, ctx);
}
uint64_t MFAccTcpApi::LinkGetUpctx(const AccTcpLink *link)
{
    return g_acc_tcp_link_get_upctx(link);
}
int32_t MFAccTcpApi::LinkNonblockSend(AccTcpLink *link, int16_t msgType, int16_t opCode, uint32_t seqNo,
                                      AccDataBuffer *data, AccDataBuffer *cbCtx)
{
    return g_acc_tcp_link_nonblock_send(link, msgType, opCode, seqNo, data, cbCtx);
}
int32_t MFAccTcpApi::LinkReplyToRequest(AccTcpLink *link, const AccMsgHeader *reqHdr, int16_t responseResult,
                                        AccDataBuffer *body)
{
    return g_acc_tcp_link_reply_to_request(link, reqHdr, responseResult, body);
}
AccDataBuffer *MFAccTcpApi::DatabufCreateAlloc(uint32_t memSize)
{
    return g_acc_databuf_create_alloc(memSize);
}
int32_t MFAccTcpApi::DatabufAllocIfNeed(AccDataBuffer *buf, uint32_t newSize)
{
    return g_acc_databuf_alloc_if_need(buf, newSize);
}
void *MFAccTcpApi::DatabufDataPtr(AccDataBuffer *buf)
{
    return g_acc_databuf_data_ptr(buf);
}
uint32_t MFAccTcpApi::DatabufDataLen(const AccDataBuffer *buf)
{
    return g_acc_databuf_data_len(buf);
}
void MFAccTcpApi::DatabufSetDataSize(AccDataBuffer *buf, uint32_t size)
{
    g_acc_databuf_set_data_size(buf, size);
}
void MFAccTcpApi::TlsUtilCloseLib()
{
    g_acc_tls_util_close_lib();
}
AccDecryptFn MFAccTcpApi::TlsUtilDefaultDecrypter()
{
    return g_acc_tls_util_default_decrypter();
}
AccDecryptFn MFAccTcpApi::TlsUtilLoadDecryptFunction(const char *decrypterLibPath)
{
    return g_acc_tls_util_load_decrypt_function(decrypterLibPath);
}

} // namespace mmc
} // namespace ock
