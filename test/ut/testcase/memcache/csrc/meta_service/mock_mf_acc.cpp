/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 *
 * UT mock：链入可执行文件，供 MFAccTcpApi::LoadLibrary 在 UT_ENABLED 下 dlopen(nullptr) 解析 mf_acc_*。
 * 解耦：不链接 libacc_tcp_net.so；在进程内配对 link 并转发 request/reply，支撑 MetaNetClient↔MetaNetServer。
 */
#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <cstring>
#include <mutex>
#include <new>
#include <set>
#include <thread>
#include <vector>
#include "mf_acc_capi.h"

std::mutex gNotifyMutex;
std::mutex gBrokenCbMutex;

namespace {

struct MockAccDatabuf {
    char *data;
    uint32_t capacity;
    uint32_t dataLen;
    int refCount;
};

struct MockAccServer;

struct MockAccLink {
    MockAccServer *owner;
    MockAccLink *peer;
    uint32_t id;
    uint64_t upctx;
    int refCount;
};

struct MockAccServer {
    int started;
    int enableListener;
    uint16_t listenPort;
    mf_acc_new_link_cb newLinkCb;
    void *newLinkUd;
    mf_acc_new_req_cb newReqCb;
    void *newReqUd;
    int16_t newReqMsgType;
    mf_acc_req_sent_cb reqSentCb;
    void *reqSentUd;
    mf_acc_link_broken_cb linkBrokenCb;
    void *linkBrokenUd;
};

std::mutex gMockMutex;
std::vector<MockAccServer *> gServers;
std::vector<MockAccLink *> gAllLinks;
uint32_t gNextLinkId = 1;
std::set<MockAccLink *> gBrokenNotified;

void NotifyLinkBrokenAsync(MockAccLink *clientLink)
{
    if (clientLink == nullptr || clientLink->owner == nullptr || clientLink->owner->linkBrokenCb == nullptr) {
        return;
    }
    mf_acc_link_broken_cb cb = clientLink->owner->linkBrokenCb;
    void *ud = clientLink->owner->linkBrokenUd;
    mf_acc_link_t *link = reinterpret_cast<mf_acc_link_t *>(clientLink);
    {
        std::lock_guard<std::mutex> lock(gNotifyMutex);
        if (!gBrokenNotified.insert(clientLink).second) {
            return;
        }
    }
    std::thread([cb, ud, link]() {
        std::lock_guard<std::mutex> cbLock(gBrokenCbMutex);
        cb(link, ud);
    }).detach();
}

void NotifyBrokenLinks(const std::vector<MockAccLink *> &clientLinks)
{
    for (auto *clientLink : clientLinks) {
        NotifyLinkBrokenAsync(clientLink);
    }
}

MockAccDatabuf *AsDatabuf(mf_acc_databuf_t *buf)
{
    return reinterpret_cast<MockAccDatabuf *>(buf);
}

MockAccLink *AsLink(mf_acc_link_t *link)
{
    return reinterpret_cast<MockAccLink *>(link);
}

MockAccServer *AsServer(mf_acc_server_t *srv)
{
    return reinterpret_cast<MockAccServer *>(srv);
}

MockAccDatabuf *CreateDatabuf(uint32_t capacity)
{
    auto *buf = new (std::nothrow) MockAccDatabuf{};
    if (buf == nullptr) {
        return nullptr;
    }
    if (capacity > 0) {
        buf->data = static_cast<char *>(std::malloc(capacity));
        if (buf->data == nullptr) {
            delete buf;
            return nullptr;
        }
    } else {
        buf->data = nullptr;
    }
    buf->capacity = capacity;
    buf->dataLen = 0;
    buf->refCount = 1;
    return buf;
}

MockAccLink *CreateLink(MockAccServer *owner)
{
    auto *link = new (std::nothrow) MockAccLink{};
    if (link == nullptr) {
        return nullptr;
    }
    link->owner = owner;
    link->peer = nullptr;
    link->id = gNextLinkId++;
    link->upctx = 0;
    link->refCount = 1;
    gAllLinks.push_back(link);
    return link;
}

void UnregisterLink(MockAccLink *link)
{
    for (auto it = gAllLinks.begin(); it != gAllLinks.end(); ++it) {
        if (*it == link) {
            gAllLinks.erase(it);
            break;
        }
    }
}

std::vector<MockAccLink *> BreakLinksForServer(MockAccServer *srv)
{
    std::vector<MockAccLink *> clientLinks;
    for (auto *link : gAllLinks) {
        if (link == nullptr || link->peer == nullptr) {
            continue;
        }
        if (link->peer->owner == srv) {
            clientLinks.push_back(link);
        }
    }
    for (auto *clientLink : clientLinks) {
        if (clientLink->peer != nullptr) {
            clientLink->peer->peer = nullptr;
            clientLink->peer = nullptr;
        }
    }
    return clientLinks;
}

MockAccServer *FindListener(uint16_t port)
{
    for (auto *srv : gServers) {
        if (srv != nullptr && srv->started && srv->enableListener && srv->listenPort == port) {
            return srv;
        }
    }
    return nullptr;
}

void DeliverRequest(MockAccLink *dstLink, int16_t msgType, int16_t opCode, uint32_t seqNo, const void *data,
                    uint32_t dataLen)
{
    if (dstLink == nullptr || dstLink->owner == nullptr || dstLink->owner->newReqCb == nullptr) {
        return;
    }
    if (dstLink->owner->newReqMsgType != 0 && dstLink->owner->newReqMsgType != msgType) {
        return;
    }
    mf_acc_msg_header_t hdr{};
    hdr.type = msgType;
    hdr.result = opCode;
    hdr.seq_no = seqNo;
    hdr.body_len = dataLen;
    (void)dstLink->owner->newReqCb(&hdr, data, dataLen, reinterpret_cast<mf_acc_link_t *>(dstLink),
                                   dstLink->owner->newReqUd);
}

void DeliverReply(MockAccLink *clientLink, const mf_acc_msg_header_t *reqHdr, int16_t responseResult,
                  mf_acc_databuf_t *body)
{
    if (clientLink == nullptr || clientLink->owner == nullptr || clientLink->owner->newReqCb == nullptr ||
        reqHdr == nullptr) {
        return;
    }
    const void *data = nullptr;
    uint32_t dataLen = 0;
    if (body != nullptr) {
        data = mf_acc_databuf_data_ptr(body);
        dataLen = mf_acc_databuf_data_len(body);
    }
    mf_acc_msg_header_t hdr{};
    hdr.type = reqHdr->type;
    hdr.result = responseResult;
    hdr.seq_no = reqHdr->seq_no;
    hdr.body_len = dataLen;
    (void)clientLink->owner->newReqCb(&hdr, data, dataLen, reinterpret_cast<mf_acc_link_t *>(clientLink),
                                      clientLink->owner->newReqUd);
}

} // namespace

extern "C" {

mf_acc_server_t *mf_acc_server_create(void)
{
    std::lock_guard<std::mutex> lock(gMockMutex);
    auto *srv = new (std::nothrow) MockAccServer{};
    if (srv == nullptr) {
        return nullptr;
    }
    srv->started = 0;
    srv->enableListener = 0;
    srv->listenPort = 0;
    srv->newLinkCb = nullptr;
    srv->newLinkUd = nullptr;
    srv->newReqCb = nullptr;
    srv->newReqUd = nullptr;
    srv->newReqMsgType = 0;
    srv->reqSentCb = nullptr;
    srv->reqSentUd = nullptr;
    srv->linkBrokenCb = nullptr;
    srv->linkBrokenUd = nullptr;
    gServers.push_back(srv);
    return reinterpret_cast<mf_acc_server_t *>(srv);
}

void mf_acc_server_destroy(mf_acc_server_t *srv)
{
    if (srv == nullptr) {
        return;
    }
    std::vector<MockAccLink *> brokenLinks;
    {
        std::lock_guard<std::mutex> lock(gMockMutex);
        auto *impl = AsServer(srv);
        brokenLinks = BreakLinksForServer(impl);
        impl->started = 0;
        for (auto it = gServers.begin(); it != gServers.end(); ++it) {
            if (*it == impl) {
                gServers.erase(it);
                break;
            }
        }
        delete impl;
    }
    NotifyBrokenLinks(brokenLinks);
}

int32_t mf_acc_server_load_dynamic_lib(mf_acc_server_t * /*srv*/, const char * /*dynLibPath*/)
{
    return 0;
}

int32_t mf_acc_server_register_decrypt_handler(mf_acc_server_t * /*srv*/, mf_acc_decrypt_fn /*fn*/)
{
    return 0;
}

int32_t mf_acc_server_register_new_link(mf_acc_server_t *srv, mf_acc_new_link_cb cb, void *userData)
{
    if (srv == nullptr) {
        return -1;
    }
    auto *impl = AsServer(srv);
    impl->newLinkCb = cb;
    impl->newLinkUd = userData;
    return 0;
}

int32_t mf_acc_server_register_new_request(mf_acc_server_t *srv, int16_t msgType, mf_acc_new_req_cb cb, void *userData)
{
    if (srv == nullptr) {
        return -1;
    }
    auto *impl = AsServer(srv);
    impl->newReqMsgType = msgType;
    impl->newReqCb = cb;
    impl->newReqUd = userData;
    return 0;
}

int32_t mf_acc_server_register_request_sent(mf_acc_server_t *srv, int16_t /*msgType*/, mf_acc_req_sent_cb cb,
                                            void *userData)
{
    if (srv == nullptr) {
        return -1;
    }
    auto *impl = AsServer(srv);
    impl->reqSentCb = cb;
    impl->reqSentUd = userData;
    return 0;
}

int32_t mf_acc_server_register_link_broken(mf_acc_server_t *srv, mf_acc_link_broken_cb cb, void *userData)
{
    if (srv == nullptr) {
        return -1;
    }
    auto *impl = AsServer(srv);
    impl->linkBrokenCb = cb;
    impl->linkBrokenUd = userData;
    return 0;
}

int32_t mf_acc_server_start(mf_acc_server_t *srv, const mf_acc_server_options_t *opt,
                            const mf_acc_tls_options_t * /*tls*/)
{
    if (srv == nullptr) {
        return -1;
    }
    std::lock_guard<std::mutex> lock(gMockMutex);
    auto *impl = AsServer(srv);
    impl->started = 1;
    if (opt != nullptr) {
        impl->enableListener = opt->enable_listener;
        impl->listenPort = opt->listen_port;
    }
    return 0;
}

void mf_acc_server_stop(mf_acc_server_t *srv)
{
    if (srv == nullptr) {
        return;
    }
    std::vector<MockAccLink *> brokenLinks;
    {
        std::lock_guard<std::mutex> lock(gMockMutex);
        auto *impl = AsServer(srv);
        brokenLinks = BreakLinksForServer(impl);
        impl->started = 0;
    }
    NotifyBrokenLinks(brokenLinks);
}

int32_t mf_acc_server_connect_peer(mf_acc_server_t *srv, const char * /*peerIp*/, uint16_t port,
                                   const mf_acc_conn_req_t *req, uint32_t /*maxRetry*/, mf_acc_link_t **outLink)
{
    if (srv == nullptr || outLink == nullptr) {
        return -1;
    }
    std::lock_guard<std::mutex> lock(gMockMutex);
    auto *clientSrv = AsServer(srv);
    auto *listener = FindListener(port);
    if (listener == nullptr) {
        return -1;
    }

    /* 丢弃 peer 已断开的 stale link，避免 ConnectToPeer(isForce=false) 误判已连接 */
    for (auto it = gAllLinks.begin(); it != gAllLinks.end();) {
        auto *link = *it;
        if (link != nullptr && link->owner == clientSrv && link->peer == nullptr && link->refCount <= 1) {
            {
                std::lock_guard<std::mutex> notifyLock(gNotifyMutex);
                if (gBrokenNotified.count(link) != 0) {
                    ++it;
                    continue;
                }
            }
            UnregisterLink(link);
            delete link;
            it = gAllLinks.erase(it);
        } else {
            ++it;
        }
    }

    MockAccLink *clientLink = CreateLink(clientSrv);
    MockAccLink *serverLink = CreateLink(listener);
    if (clientLink == nullptr || serverLink == nullptr) {
        delete clientLink;
        delete serverLink;
        return -1;
    }
    clientLink->peer = serverLink;
    serverLink->peer = clientLink;
    gBrokenNotified.erase(clientLink);
    if (req != nullptr) {
        clientLink->upctx = req->rank_id;
    }

    if (listener->newLinkCb != nullptr) {
        mf_acc_conn_req_t connReq{};
        if (req != nullptr) {
            connReq = *req;
        }
        (void)listener->newLinkCb(&connReq, reinterpret_cast<mf_acc_link_t *>(serverLink), listener->newLinkUd);
    }

    *outLink = reinterpret_cast<mf_acc_link_t *>(clientLink);
    return 0;
}

void mf_acc_link_ref(mf_acc_link_t *link)
{
    if (link != nullptr) {
        ++AsLink(link)->refCount;
    }
}

void mf_acc_link_unref(mf_acc_link_t *link)
{
    if (link == nullptr) {
        return;
    }
    auto *impl = AsLink(link);
    if (--impl->refCount > 0) {
        return;
    }
    if (impl->peer != nullptr) {
        impl->peer->peer = nullptr;
        impl->peer = nullptr;
    }
    UnregisterLink(impl);
    delete impl;
}

uint32_t mf_acc_link_id(const mf_acc_link_t *link)
{
    return link != nullptr ? AsLink(const_cast<mf_acc_link_t *>(link))->id : 0;
}

void mf_acc_link_set_upctx(mf_acc_link_t *link, uint64_t ctx)
{
    if (link != nullptr) {
        AsLink(link)->upctx = ctx;
    }
}

uint64_t mf_acc_link_get_upctx(const mf_acc_link_t *link)
{
    return link != nullptr ? AsLink(const_cast<mf_acc_link_t *>(link))->upctx : 0;
}

int32_t mf_acc_link_nonblock_send(mf_acc_link_t *link, int16_t msgType, int16_t opCode, uint32_t seqNo,
                                  mf_acc_databuf_t *data, mf_acc_databuf_t *cbCtx)
{
    MockAccLink *srcLink = AsLink(link);
    if (srcLink == nullptr) {
        mf_acc_databuf_unref(data);
        return -1;
    }
    if (srcLink->peer == nullptr) {
        mf_acc_databuf_unref(data);
        return -1;
    }

    const void *payload = nullptr;
    uint32_t payloadLen = 0;
    if (data != nullptr) {
        payload = mf_acc_databuf_data_ptr(data);
        payloadLen = mf_acc_databuf_data_len(data);
    }

    std::lock_guard<std::mutex> lock(gMockMutex);
    DeliverRequest(srcLink->peer, msgType, opCode, seqNo, payload, payloadLen);

    if (srcLink->owner != nullptr && srcLink->owner->reqSentCb != nullptr) {
        mf_acc_msg_header_t hdr{};
        hdr.type = msgType;
        hdr.result = opCode;
        hdr.seq_no = seqNo;
        hdr.body_len = payloadLen;
        (void)srcLink->owner->reqSentCb(0, &hdr, cbCtx, srcLink->owner->reqSentUd);
    }

    mf_acc_databuf_unref(data);
    return 0;
}

int32_t mf_acc_link_reply_to_request(mf_acc_link_t *link, const mf_acc_msg_header_t *reqHdr, int16_t responseResult,
                                     mf_acc_databuf_t *body)
{
    MockAccLink *serverLink = AsLink(link);
    if (serverLink == nullptr || serverLink->peer == nullptr) {
        mf_acc_databuf_unref(body);
        return -1;
    }

    std::lock_guard<std::mutex> lock(gMockMutex);
    DeliverReply(serverLink->peer, reqHdr, responseResult, body);
    mf_acc_databuf_unref(body);
    return 0;
}

mf_acc_databuf_t *mf_acc_databuf_create_alloc(uint32_t memSize)
{
    return reinterpret_cast<mf_acc_databuf_t *>(CreateDatabuf(memSize));
}

mf_acc_databuf_t *mf_acc_databuf_create_view(const void *data, uint32_t size)
{
    auto *buf = CreateDatabuf(size);
    if (buf == nullptr) {
        return nullptr;
    }
    if (data != nullptr && size > 0) {
        std::memcpy(buf->data, data, size);
        buf->dataLen = size;
    }
    return reinterpret_cast<mf_acc_databuf_t *>(buf);
}

void mf_acc_databuf_unref(mf_acc_databuf_t *buf)
{
    if (buf == nullptr) {
        return;
    }
    auto *impl = AsDatabuf(buf);
    if (--impl->refCount > 0) {
        return;
    }
    if (impl->data != nullptr) {
        std::free(impl->data);
    }
    delete impl;
}

int32_t mf_acc_databuf_alloc_if_need(mf_acc_databuf_t *buf, uint32_t newSize)
{
    if (buf == nullptr) {
        return -1;
    }
    auto *impl = AsDatabuf(buf);
    if (newSize <= impl->capacity) {
        return 0;
    }
    auto *newData = static_cast<char *>(std::realloc(impl->data, newSize));
    if (newData == nullptr) {
        return -1;
    }
    impl->data = newData;
    impl->capacity = newSize;
    return 0;
}

void *mf_acc_databuf_data_ptr(mf_acc_databuf_t *buf)
{
    return buf != nullptr ? AsDatabuf(buf)->data : nullptr;
}

uint32_t mf_acc_databuf_data_len(const mf_acc_databuf_t *buf)
{
    return buf != nullptr ? AsDatabuf(const_cast<mf_acc_databuf_t *>(buf))->dataLen : 0;
}

void mf_acc_databuf_set_data_size(mf_acc_databuf_t *buf, uint32_t size)
{
    if (buf != nullptr) {
        AsDatabuf(buf)->dataLen = size;
    }
}

void mf_tls_util_close_lib(void)
{
}

mf_acc_decrypt_fn mf_tls_util_default_decrypter(void)
{
    return nullptr;
}

mf_acc_decrypt_fn mf_tls_util_load_decrypt_function(const char * /*decrypterLibPath*/)
{
    return nullptr;
}

} // extern "C"

extern "C" void mock_acc_ut_drain_notifications(void)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    std::lock_guard<std::mutex> lock(gNotifyMutex);
    gBrokenNotified.clear();
}
