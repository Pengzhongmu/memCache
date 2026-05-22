/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 *
 * UT mock：链入可执行文件，供 MFAccTcpApi::LoadLibrary 在 UT_ENABLED 下 dlopen(nullptr) 解析 acc_* 符号。
 * 解耦：不链接 libacc_tcp_net.so；在进程内配对 link 并转发 request/reply，支撑 MetaNetClient↔MetaNetServer。
 */
#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <cstring>
#include <future>
#include <mutex>
#include <new>
#include <set>
#include <vector>
#include "acc_capi_types.h"

std::mutex gNotifyMutex;
static std::mutex gBrokenFutureMutex;
static std::vector<std::future<void>> gBrokenFutures;

namespace {

extern "C" void acc_tcp_link_unref(AccTcpLink *link);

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
    AccNewLinkFn newLinkCb;
    void *newLinkUd;
    AccNewReqFn newReqCb;
    void *newReqUd;
    int16_t newReqMsgType;
    AccReqSentFn reqSentCb;
    void *reqSentUd;
    AccLinkBrokenFn linkBrokenCb;
    void *linkBrokenUd;
};

std::mutex gMockMutex;
std::vector<MockAccServer *> gServers;
std::vector<MockAccLink *> gAllLinks;
uint32_t gNextLinkId = 1;
std::set<MockAccLink *> gBrokenNotified;

bool IsLinkAlive(MockAccLink *link)
{
    if (link == nullptr) {
        return false;
    }
    for (auto *known : gAllLinks) {
        if (known == link) {
            return true;
        }
    }
    return false;
}

void NotifyLinkBrokenAsync(MockAccLink *clientLink)
{
    if (clientLink == nullptr || clientLink->owner == nullptr || clientLink->owner->linkBrokenCb == nullptr) {
        return;
    }
    AccLinkBrokenFn cb = clientLink->owner->linkBrokenCb;
    void *ud = clientLink->owner->linkBrokenUd;
    AccTcpLink *link = reinterpret_cast<AccTcpLink *>(clientLink);
    {
        std::lock_guard<std::mutex> lock(gMockMutex);
        for (auto *other : gAllLinks) {
            if (other != nullptr && other->owner == clientLink->owner && other->peer != nullptr && other != clientLink) {
                return;
            }
        }
    }
    {
        std::lock_guard<std::mutex> lock(gNotifyMutex);
        if (!gBrokenNotified.insert(clientLink).second) {
            return;
        }
    }
    ++clientLink->refCount;
    std::lock_guard<std::mutex> futureLock(gBrokenFutureMutex);
    gBrokenFutures.push_back(std::async(std::launch::async, [cb, ud, link]() {
        struct LinkRefGuard {
            AccTcpLink *heldLink;
            explicit LinkRefGuard(AccTcpLink *linkIn) : heldLink(linkIn) {}
            ~LinkRefGuard()
            {
                acc_tcp_link_unref(heldLink);
            }
        } guard(link);
        {
            std::lock_guard<std::mutex> lock(gMockMutex);
            if (!IsLinkAlive(reinterpret_cast<MockAccLink *>(link))) {
                return;
            }
        }
        cb(link, ud);
    }));
}

void NotifyBrokenLinks(const std::vector<MockAccLink *> &clientLinks)
{
    for (auto *clientLink : clientLinks) {
        NotifyLinkBrokenAsync(clientLink);
    }
}

void RetryAllBrokenClientLinksUnlocked()
{
    std::vector<MockAccLink *> toNotify;
    std::set<MockAccServer *> notifiedClients;
    for (auto *link : gAllLinks) {
        if (link == nullptr || link->peer != nullptr || link->owner == nullptr || link->owner->enableListener ||
            link->owner->linkBrokenCb == nullptr) {
            continue;
        }
        bool hasActiveLink = false;
        for (auto *other : gAllLinks) {
            if (other != nullptr && other->owner == link->owner && other->peer != nullptr) {
                hasActiveLink = true;
                break;
            }
        }
        if (hasActiveLink) {
            continue;
        }
        if (!notifiedClients.insert(link->owner).second) {
            continue;
        }
        {
            std::lock_guard<std::mutex> notifyLock(gNotifyMutex);
            gBrokenNotified.erase(link);
        }
        toNotify.push_back(link);
    }
    NotifyBrokenLinks(toNotify);
}

void RetryAllBrokenClientLinks()
{
    std::lock_guard<std::mutex> lock(gMockMutex);
    RetryAllBrokenClientLinksUnlocked();
}

MockAccDatabuf *AsDatabuf(AccDataBuffer *buf)
{
    return reinterpret_cast<MockAccDatabuf *>(buf);
}

MockAccLink *AsLink(AccTcpLink *link)
{
    return reinterpret_cast<MockAccLink *>(link);
}

MockAccServer *AsServer(AccTcpServer *srv)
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
    {
        std::lock_guard<std::mutex> notifyLock(gNotifyMutex);
        gBrokenNotified.erase(link);
    }
    for (auto it = gAllLinks.begin(); it != gAllLinks.end(); ++it) {
        if (*it == link) {
            gAllLinks.erase(it);
            break;
        }
    }
}

void PurgeStaleLinksForClient(MockAccServer *clientSrv)
{
    if (clientSrv == nullptr) {
        return;
    }
    for (auto it = gAllLinks.begin(); it != gAllLinks.end();) {
        auto *link = *it;
        if (link == nullptr || link->owner != clientSrv || link->peer != nullptr || link->refCount > 1) {
            ++it;
            continue;
        }
        {
            std::lock_guard<std::mutex> notifyLock(gNotifyMutex);
            if (gBrokenNotified.count(link) > 0) {
                ++it;
                continue;
            }
            gBrokenNotified.erase(link);
        }
        it = gAllLinks.erase(it);
        delete link;
    }
}

void PurgeAllStaleClientLinks()
{
    for (auto *srv : gServers) {
        if (srv != nullptr && !srv->enableListener) {
            PurgeStaleLinksForClient(srv);
        }
    }
}

std::vector<MockAccLink *> BreakLinksForServer(MockAccServer *srv)
{
    std::vector<MockAccLink *> clientLinks;
    std::set<MockAccServer *> notifiedClients;
    for (auto *link : gAllLinks) {
        if (link == nullptr || link->peer == nullptr) {
            continue;
        }
        if (link->peer->owner != srv) {
            continue;
        }
        if (notifiedClients.insert(link->owner).second) {
            clientLinks.push_back(link);
        }
        link->peer->peer = nullptr;
        link->peer = nullptr;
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
    AccMsgHeader hdr{};
    hdr.type = msgType;
    hdr.result = opCode;
    hdr.seqNo = seqNo;
    hdr.bodyLen = dataLen;
    (void)dstLink->owner->newReqCb(&hdr, data, dataLen, reinterpret_cast<AccTcpLink *>(dstLink),
                                   dstLink->owner->newReqUd);
}

void DeliverReply(MockAccLink *clientLink, const AccMsgHeader *reqHdr, int16_t responseResult,
                  AccDataBuffer *body)
{
    if (clientLink == nullptr || clientLink->owner == nullptr || clientLink->owner->newReqCb == nullptr ||
        reqHdr == nullptr) {
        return;
    }
    const void *data = nullptr;
    uint32_t dataLen = 0;
    if (body != nullptr) {
        auto *db = AsDatabuf(body);
        data = db->data;
        dataLen = db->dataLen;
    }
    AccMsgHeader hdr{};
    hdr.type = reqHdr->type;
    hdr.result = responseResult;
    hdr.seqNo = reqHdr->seqNo;
    hdr.bodyLen = dataLen;
    (void)clientLink->owner->newReqCb(&hdr, data, dataLen, reinterpret_cast<AccTcpLink *>(clientLink),
                                      clientLink->owner->newReqUd);
}

} // namespace

extern "C" {

void acc_databuf_unref(AccDataBuffer *buf);

AccTcpServer *acc_tcp_server_create(void)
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
    return reinterpret_cast<AccTcpServer *>(srv);
}

void acc_tcp_server_destroy(AccTcpServer *srv)
{
    if (srv == nullptr) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(gMockMutex);
        auto *impl = AsServer(srv);
        (void)BreakLinksForServer(impl);
        impl->started = 0;
        impl->linkBrokenCb = nullptr;
        impl->linkBrokenUd = nullptr;
        for (auto it = gServers.begin(); it != gServers.end(); ++it) {
            if (*it == impl) {
                gServers.erase(it);
                break;
            }
        }
        delete impl;
    }
}

int32_t acc_tcp_server_load_dynamic_lib(AccTcpServer * /*srv*/, const char * /*dynLibPath*/)
{
    return 0;
}

int32_t acc_tcp_server_register_decrypt_handler(AccTcpServer * /*srv*/, AccDecryptFn /*fn*/)
{
    return 0;
}

int32_t acc_tcp_server_register_new_link(AccTcpServer *srv, AccNewLinkFn cb, void *userData)
{
    if (srv == nullptr) {
        return -1;
    }
    auto *impl = AsServer(srv);
    impl->newLinkCb = cb;
    impl->newLinkUd = userData;
    return 0;
}

int32_t acc_tcp_server_register_new_request(AccTcpServer *srv, int16_t msgType, AccNewReqFn cb, void *userData)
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

int32_t acc_tcp_server_register_request_sent(AccTcpServer *srv, int16_t /*msgType*/, AccReqSentFn cb,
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

int32_t acc_tcp_server_register_link_broken(AccTcpServer *srv, AccLinkBrokenFn cb, void *userData)
{
    if (srv == nullptr) {
        return -1;
    }
    auto *impl = AsServer(srv);
    impl->linkBrokenCb = cb;
    impl->linkBrokenUd = userData;
    return 0;
}

int32_t acc_tcp_server_start(AccTcpServer *srv, const AccTcpServerOptions *opt,
                            const AccTlsOption * /*tls*/)
{
    if (srv == nullptr) {
        return -1;
    }
    std::lock_guard<std::mutex> lock(gMockMutex);
    auto *impl = AsServer(srv);
    impl->started = 1;
    if (opt != nullptr) {
        impl->enableListener = opt->enableListener;
        impl->listenPort = opt->listenPort;
    }
    return 0;
}

void acc_tcp_server_stop(AccTcpServer *srv)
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

int32_t acc_tcp_server_connect_peer(AccTcpServer *srv, const char * /*peerIp*/, uint16_t port,
                                   const AccConnReq *req, uint32_t /*maxRetry*/, AccTcpLink **outLink)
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

    PurgeStaleLinksForClient(clientSrv);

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
        clientLink->upctx = req->rankId;
    }

    if (listener->newLinkCb != nullptr) {
        AccConnReq connReq{};
        if (req != nullptr) {
            connReq = *req;
        }
        (void)listener->newLinkCb(&connReq, reinterpret_cast<AccTcpLink *>(serverLink), listener->newLinkUd);
    }

    *outLink = reinterpret_cast<AccTcpLink *>(clientLink);
    return 0;
}

void acc_tcp_link_ref(AccTcpLink *link)
{
    if (link != nullptr) {
        ++AsLink(link)->refCount;
    }
}

void acc_tcp_link_unref(AccTcpLink *link)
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

uint32_t acc_tcp_link_id(const AccTcpLink *link)
{
    return link != nullptr ? AsLink(const_cast<AccTcpLink *>(link))->id : 0;
}

void acc_tcp_link_set_upctx(AccTcpLink *link, uint64_t ctx)
{
    if (link != nullptr) {
        AsLink(link)->upctx = ctx;
    }
}

uint64_t acc_tcp_link_get_upctx(const AccTcpLink *link)
{
    return link != nullptr ? AsLink(const_cast<AccTcpLink *>(link))->upctx : 0;
}

int32_t acc_tcp_link_nonblock_send(AccTcpLink *link, int16_t msgType, int16_t opCode, uint32_t seqNo,
                                  AccDataBuffer *data, AccDataBuffer *cbCtx)
{
    MockAccLink *srcLink = AsLink(link);
    if (srcLink == nullptr) {
        acc_databuf_unref(data);
        return -1;
    }
    if (srcLink->peer == nullptr) {
        acc_databuf_unref(data);
        return -1;
    }

    const void *payload = nullptr;
    uint32_t payloadLen = 0;
    if (data != nullptr) {
        auto *db = AsDatabuf(data);
        payload = db->data;
        payloadLen = db->dataLen;
    }

    std::lock_guard<std::mutex> lock(gMockMutex);
    DeliverRequest(srcLink->peer, msgType, opCode, seqNo, payload, payloadLen);

    if (srcLink->owner != nullptr && srcLink->owner->reqSentCb != nullptr) {
        AccMsgHeader hdr{};
        hdr.type = msgType;
        hdr.result = opCode;
        hdr.seqNo = seqNo;
        hdr.bodyLen = payloadLen;
        (void)srcLink->owner->reqSentCb(0, &hdr, cbCtx, srcLink->owner->reqSentUd);
    }

    acc_databuf_unref(data);
    return 0;
}

int32_t acc_tcp_link_reply_to_request(AccTcpLink *link, const AccMsgHeader *reqHdr, int16_t responseResult,
                                     AccDataBuffer *body)
{
    MockAccLink *serverLink = AsLink(link);
    if (serverLink == nullptr || serverLink->peer == nullptr) {
        acc_databuf_unref(body);
        return -1;
    }

    std::lock_guard<std::mutex> lock(gMockMutex);
    DeliverReply(serverLink->peer, reqHdr, responseResult, body);
    acc_databuf_unref(body);
    return 0;
}

AccDataBuffer *acc_databuf_create_alloc(uint32_t memSize)
{
    return reinterpret_cast<AccDataBuffer *>(CreateDatabuf(memSize));
}

void acc_databuf_unref(AccDataBuffer *buf)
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

int32_t acc_databuf_alloc_if_need(AccDataBuffer *buf, uint32_t newSize)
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

void *acc_databuf_data_ptr(AccDataBuffer *buf)
{
    return buf != nullptr ? AsDatabuf(buf)->data : nullptr;
}

uint32_t acc_databuf_data_len(const AccDataBuffer *buf)
{
    return buf != nullptr ? AsDatabuf(const_cast<AccDataBuffer *>(buf))->dataLen : 0;
}

void acc_databuf_set_data_size(AccDataBuffer *buf, uint32_t size)
{
    if (buf != nullptr) {
        AsDatabuf(buf)->dataLen = size;
    }
}

void acc_tls_util_close_lib(void)
{
}

AccDecryptFn acc_tls_util_default_decrypter(void)
{
    return nullptr;
}

AccDecryptFn acc_tls_util_load_decrypt_function(const char * /*decrypterLibPath*/)
{
    return nullptr;
}

} // extern "C"

static void WaitBrokenFutures(bool strict)
{
    std::vector<std::future<void>> pending;
    {
        std::lock_guard<std::mutex> futureLock(gBrokenFutureMutex);
        pending.swap(gBrokenFutures);
    }
    for (auto &f : pending) {
        if (!f.valid()) {
            continue;
        }
        if (strict) {
            f.wait();
        } else {
            (void)f.wait_for(std::chrono::milliseconds(100));
        }
    }
}

extern "C" void mock_acc_ut_drain_notifications(void)
{
    WaitBrokenFutures(false);
    std::lock_guard<std::mutex> lock(gNotifyMutex);
    gBrokenNotified.clear();
}

extern "C" void mock_acc_ut_drain_notifications_strict(void)
{
    WaitBrokenFutures(true);
    std::lock_guard<std::mutex> lock(gNotifyMutex);
    gBrokenNotified.clear();
}

extern "C" void mock_acc_ut_purge_stale_acc_links(void)
{
    std::lock_guard<std::mutex> lock(gMockMutex);
    PurgeAllStaleClientLinks();
}

extern "C" void mock_acc_ut_retry_broken_links(void)
{
    RetryAllBrokenClientLinks();
}
