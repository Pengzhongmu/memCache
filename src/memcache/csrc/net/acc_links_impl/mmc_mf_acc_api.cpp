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

static mf_acc_server_t *(*g_mf_acc_server_create)(void) = nullptr;
static void (*g_mf_acc_server_destroy)(mf_acc_server_t *) = nullptr;
static int32_t (*g_mf_acc_server_load_dynamic_lib)(mf_acc_server_t *, const char *) = nullptr;
static int32_t (*g_mf_acc_server_register_decrypt_handler)(mf_acc_server_t *, mf_acc_decrypt_fn) = nullptr;
static int32_t (*g_mf_acc_server_register_new_link)(mf_acc_server_t *, mf_acc_new_link_cb, void *) = nullptr;
static int32_t (*g_mf_acc_server_register_new_request)(mf_acc_server_t *, int16_t, mf_acc_new_req_cb, void *) =
    nullptr;
static int32_t (*g_mf_acc_server_register_request_sent)(mf_acc_server_t *, int16_t, mf_acc_req_sent_cb, void *) =
    nullptr;
static int32_t (*g_mf_acc_server_register_link_broken)(mf_acc_server_t *, mf_acc_link_broken_cb, void *) = nullptr;
static int32_t (*g_mf_acc_server_start)(mf_acc_server_t *, const mf_acc_server_options_t *,
                                          const mf_acc_tls_options_t *) = nullptr;
static void (*g_mf_acc_server_stop)(mf_acc_server_t *) = nullptr;
static int32_t (*g_mf_acc_server_connect_peer)(mf_acc_server_t *, const char *, uint16_t, const mf_acc_conn_req_t *,
                                               uint32_t, mf_acc_link_t **) = nullptr;
static void (*g_mf_acc_link_ref)(mf_acc_link_t *) = nullptr;
static void (*g_mf_acc_link_unref)(mf_acc_link_t *) = nullptr;
static uint32_t (*g_mf_acc_link_id)(const mf_acc_link_t *) = nullptr;
static void (*g_mf_acc_link_set_upctx)(mf_acc_link_t *, uint64_t) = nullptr;
static uint64_t (*g_mf_acc_link_get_upctx)(const mf_acc_link_t *) = nullptr;
static int32_t (*g_mf_acc_link_nonblock_send)(mf_acc_link_t *, int16_t, int16_t, uint32_t, mf_acc_databuf_t *,
                                              mf_acc_databuf_t *) = nullptr;
static int32_t (*g_mf_acc_link_reply_to_request)(mf_acc_link_t *, const mf_acc_msg_header_t *, int16_t,
                                                 mf_acc_databuf_t *) = nullptr;
static mf_acc_databuf_t *(*g_mf_acc_databuf_create_alloc)(uint32_t) = nullptr;
static mf_acc_databuf_t *(*g_mf_acc_databuf_create_view)(const void *, uint32_t) = nullptr;
static void (*g_mf_acc_databuf_unref)(mf_acc_databuf_t *) = nullptr;
static int32_t (*g_mf_acc_databuf_alloc_if_need)(mf_acc_databuf_t *, uint32_t) = nullptr;
static void *(*g_mf_acc_databuf_data_ptr)(mf_acc_databuf_t *) = nullptr;
static uint32_t (*g_mf_acc_databuf_data_len)(const mf_acc_databuf_t *) = nullptr;
static void (*g_mf_acc_databuf_set_data_size)(mf_acc_databuf_t *, uint32_t) = nullptr;
static void (*g_mf_tls_util_close_lib)(void) = nullptr;
static mf_acc_decrypt_fn (*g_mf_tls_util_default_decrypter)(void) = nullptr;
static mf_acc_decrypt_fn (*g_mf_tls_util_load_decrypt_function)(const char *) = nullptr;

void MFAccTcpApi::DatabufUnref(mf_acc_databuf_t *p)
{
    if (p != nullptr && g_mf_acc_databuf_unref != nullptr) {
        g_mf_acc_databuf_unref(p);
    }
}

MmcAccDataBufPtr MmcAccShareBuf(mf_acc_databuf_t *raw)
{
    return MmcAccDataBufPtr(raw, [](mf_acc_databuf_t *p) { MFAccTcpApi::DatabufUnref(p); });
}

Result MFAccTcpApi::LoadLibrary(const std::string &libDirPath)
{
    std::lock_guard<std::mutex> guard(gMutex);
    if (gLoaded) {
        return MMC_OK;
    }
    std::string realPath;
#ifdef UT_ENABLED
    /* UT 默认 dlopen(nullptr) 从可执行文件解析桩符号；若已设置 MMC_MF_LIB_DIR（或传入非空目录）则加载真实 libacc_tcp_net.so，
     * 以支撑需真实 Acc TCP 的用例（如 TestMmcacheStore）。 */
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

    DL_LOAD_SYM(g_mf_acc_server_create, decltype(g_mf_acc_server_create), gHandle, "mf_acc_server_create");
    DL_LOAD_SYM(g_mf_acc_server_destroy, decltype(g_mf_acc_server_destroy), gHandle, "mf_acc_server_destroy");
    DL_LOAD_SYM(g_mf_acc_server_load_dynamic_lib, decltype(g_mf_acc_server_load_dynamic_lib), gHandle,
                "mf_acc_server_load_dynamic_lib");
    DL_LOAD_SYM(g_mf_acc_server_register_decrypt_handler, decltype(g_mf_acc_server_register_decrypt_handler), gHandle,
                "mf_acc_server_register_decrypt_handler");
    DL_LOAD_SYM(g_mf_acc_server_register_new_link, decltype(g_mf_acc_server_register_new_link), gHandle,
                "mf_acc_server_register_new_link");
    DL_LOAD_SYM(g_mf_acc_server_register_new_request, decltype(g_mf_acc_server_register_new_request), gHandle,
                "mf_acc_server_register_new_request");
    DL_LOAD_SYM(g_mf_acc_server_register_request_sent, decltype(g_mf_acc_server_register_request_sent), gHandle,
                "mf_acc_server_register_request_sent");
    DL_LOAD_SYM(g_mf_acc_server_register_link_broken, decltype(g_mf_acc_server_register_link_broken), gHandle,
                "mf_acc_server_register_link_broken");
    DL_LOAD_SYM(g_mf_acc_server_start, decltype(g_mf_acc_server_start), gHandle, "mf_acc_server_start");
    DL_LOAD_SYM(g_mf_acc_server_stop, decltype(g_mf_acc_server_stop), gHandle, "mf_acc_server_stop");
    DL_LOAD_SYM(g_mf_acc_server_connect_peer, decltype(g_mf_acc_server_connect_peer), gHandle,
                "mf_acc_server_connect_peer");
    DL_LOAD_SYM(g_mf_acc_link_ref, decltype(g_mf_acc_link_ref), gHandle, "mf_acc_link_ref");
    DL_LOAD_SYM(g_mf_acc_link_unref, decltype(g_mf_acc_link_unref), gHandle, "mf_acc_link_unref");
    DL_LOAD_SYM(g_mf_acc_link_id, decltype(g_mf_acc_link_id), gHandle, "mf_acc_link_id");
    DL_LOAD_SYM(g_mf_acc_link_set_upctx, decltype(g_mf_acc_link_set_upctx), gHandle, "mf_acc_link_set_upctx");
    DL_LOAD_SYM(g_mf_acc_link_get_upctx, decltype(g_mf_acc_link_get_upctx), gHandle, "mf_acc_link_get_upctx");
    DL_LOAD_SYM(g_mf_acc_link_nonblock_send, decltype(g_mf_acc_link_nonblock_send), gHandle, "mf_acc_link_nonblock_send");
    DL_LOAD_SYM(g_mf_acc_link_reply_to_request, decltype(g_mf_acc_link_reply_to_request), gHandle,
                "mf_acc_link_reply_to_request");
    DL_LOAD_SYM(g_mf_acc_databuf_create_alloc, decltype(g_mf_acc_databuf_create_alloc), gHandle,
                "mf_acc_databuf_create_alloc");
    DL_LOAD_SYM(g_mf_acc_databuf_create_view, decltype(g_mf_acc_databuf_create_view), gHandle,
                "mf_acc_databuf_create_view");
    DL_LOAD_SYM(g_mf_acc_databuf_unref, decltype(g_mf_acc_databuf_unref), gHandle, "mf_acc_databuf_unref");
    DL_LOAD_SYM(g_mf_acc_databuf_alloc_if_need, decltype(g_mf_acc_databuf_alloc_if_need), gHandle,
                "mf_acc_databuf_alloc_if_need");
    DL_LOAD_SYM(g_mf_acc_databuf_data_ptr, decltype(g_mf_acc_databuf_data_ptr), gHandle, "mf_acc_databuf_data_ptr");
    DL_LOAD_SYM(g_mf_acc_databuf_data_len, decltype(g_mf_acc_databuf_data_len), gHandle, "mf_acc_databuf_data_len");
    DL_LOAD_SYM(g_mf_acc_databuf_set_data_size, decltype(g_mf_acc_databuf_set_data_size), gHandle,
                "mf_acc_databuf_set_data_size");
    DL_LOAD_SYM(g_mf_tls_util_close_lib, decltype(g_mf_tls_util_close_lib), gHandle, "mf_tls_util_close_lib");
    DL_LOAD_SYM(g_mf_tls_util_default_decrypter, decltype(g_mf_tls_util_default_decrypter), gHandle,
                "mf_tls_util_default_decrypter");
    DL_LOAD_SYM(g_mf_tls_util_load_decrypt_function, decltype(g_mf_tls_util_load_decrypt_function), gHandle,
                "mf_tls_util_load_decrypt_function");

    gLoaded = true;
    return MMC_OK;
}

mf_acc_server_t *MFAccTcpApi::ServerCreate()
{
    return g_mf_acc_server_create();
}
void MFAccTcpApi::ServerDestroy(mf_acc_server_t *srv)
{
    g_mf_acc_server_destroy(srv);
}
int32_t MFAccTcpApi::ServerLoadDynamicLib(mf_acc_server_t *srv, const char *dynLibPath)
{
    return g_mf_acc_server_load_dynamic_lib(srv, dynLibPath);
}
int32_t MFAccTcpApi::ServerRegisterDecryptHandler(mf_acc_server_t *srv, mf_acc_decrypt_fn fn)
{
    return g_mf_acc_server_register_decrypt_handler(srv, fn);
}
int32_t MFAccTcpApi::ServerRegisterNewLink(mf_acc_server_t *srv, mf_acc_new_link_cb cb, void *userData)
{
    return g_mf_acc_server_register_new_link(srv, cb, userData);
}
int32_t MFAccTcpApi::ServerRegisterNewRequest(mf_acc_server_t *srv, int16_t msgType, mf_acc_new_req_cb cb,
                                              void *userData)
{
    return g_mf_acc_server_register_new_request(srv, msgType, cb, userData);
}
int32_t MFAccTcpApi::ServerRegisterRequestSent(mf_acc_server_t *srv, int16_t msgType, mf_acc_req_sent_cb cb,
                                               void *userData)
{
    return g_mf_acc_server_register_request_sent(srv, msgType, cb, userData);
}
int32_t MFAccTcpApi::ServerRegisterLinkBroken(mf_acc_server_t *srv, mf_acc_link_broken_cb cb, void *userData)
{
    return g_mf_acc_server_register_link_broken(srv, cb, userData);
}
int32_t MFAccTcpApi::ServerStart(mf_acc_server_t *srv, const mf_acc_server_options_t *opt,
                                 const mf_acc_tls_options_t *tls)
{
    return g_mf_acc_server_start(srv, opt, tls);
}
void MFAccTcpApi::ServerStop(mf_acc_server_t *srv)
{
    g_mf_acc_server_stop(srv);
}
int32_t MFAccTcpApi::ServerConnectPeer(mf_acc_server_t *srv, const char *peerIp, uint16_t port,
                                       const mf_acc_conn_req_t *req, uint32_t maxRetry, mf_acc_link_t **outLink)
{
    return g_mf_acc_server_connect_peer(srv, peerIp, port, req, maxRetry, outLink);
}
void MFAccTcpApi::LinkRef(mf_acc_link_t *link)
{
    g_mf_acc_link_ref(link);
}
void MFAccTcpApi::LinkUnref(mf_acc_link_t *link)
{
    g_mf_acc_link_unref(link);
}
uint32_t MFAccTcpApi::LinkId(const mf_acc_link_t *link)
{
    return g_mf_acc_link_id(link);
}
void MFAccTcpApi::LinkSetUpctx(mf_acc_link_t *link, uint64_t ctx)
{
    g_mf_acc_link_set_upctx(link, ctx);
}
uint64_t MFAccTcpApi::LinkGetUpctx(const mf_acc_link_t *link)
{
    return g_mf_acc_link_get_upctx(link);
}
int32_t MFAccTcpApi::LinkNonblockSend(mf_acc_link_t *link, int16_t msgType, int16_t opCode, uint32_t seqNo,
                                      mf_acc_databuf_t *data, mf_acc_databuf_t *cbCtx)
{
    return g_mf_acc_link_nonblock_send(link, msgType, opCode, seqNo, data, cbCtx);
}
int32_t MFAccTcpApi::LinkReplyToRequest(mf_acc_link_t *link, const mf_acc_msg_header_t *reqHdr, int16_t responseResult,
                                        mf_acc_databuf_t *body)
{
    return g_mf_acc_link_reply_to_request(link, reqHdr, responseResult, body);
}
mf_acc_databuf_t *MFAccTcpApi::DatabufCreateAlloc(uint32_t memSize)
{
    return g_mf_acc_databuf_create_alloc(memSize);
}
mf_acc_databuf_t *MFAccTcpApi::DatabufCreateView(const void *data, uint32_t size)
{
    return g_mf_acc_databuf_create_view(data, size);
}
int32_t MFAccTcpApi::DatabufAllocIfNeed(mf_acc_databuf_t *buf, uint32_t newSize)
{
    return g_mf_acc_databuf_alloc_if_need(buf, newSize);
}
void *MFAccTcpApi::DatabufDataPtr(mf_acc_databuf_t *buf)
{
    return g_mf_acc_databuf_data_ptr(buf);
}
uint32_t MFAccTcpApi::DatabufDataLen(const mf_acc_databuf_t *buf)
{
    return g_mf_acc_databuf_data_len(buf);
}
void MFAccTcpApi::DatabufSetDataSize(mf_acc_databuf_t *buf, uint32_t size)
{
    g_mf_acc_databuf_set_data_size(buf, size);
}
void MFAccTcpApi::TlsUtilCloseLib()
{
    g_mf_tls_util_close_lib();
}
mf_acc_decrypt_fn MFAccTcpApi::TlsUtilDefaultDecrypter()
{
    return g_mf_tls_util_default_decrypter();
}
mf_acc_decrypt_fn MFAccTcpApi::TlsUtilLoadDecryptFunction(const char *decrypterLibPath)
{
    return g_mf_tls_util_load_decrypt_function(decrypterLibPath);
}

} // namespace mmc
} // namespace ock
