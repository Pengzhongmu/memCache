/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemFabric_Hybrid is licensed under Mulan PSL v2.
 *
 * Acc TCP layout-compatible POD types and opaque handles for MemCache compile-time use.
 * Full function ABI lives in MF libacc_tcp_net.so (acc_capi.h), loaded via MFAccTcpApi / mf_acc_api dlopen.
 */
#ifndef ACC_CAPI_TYPES_H
#define ACC_CAPI_TYPES_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct AccTcpServer AccTcpServer;
typedef struct AccTcpLink AccTcpLink;
typedef struct AccDataBuffer AccDataBuffer;

/** Layout matches ock::acc::AccConnReq (see acc_def.h). */
typedef struct AccConnReq {
    int16_t magic;
    int16_t version;
    int8_t reconnect;
    int8_t reserved[3];
    uint64_t rankId;
} AccConnReq;

/** Layout matches ock::acc::AccMsgHeader (see acc_def.h). */
typedef struct AccMsgHeader {
    int16_t type;
    int16_t result;
    uint32_t bodyLen;
    uint32_t seqNo;
    uint32_t crc;
} AccMsgHeader;

typedef struct AccTcpServerOptions {
    char listenIp[256];
    uint16_t listenPort;
    uint16_t workerCount;
    int16_t workerThreadPriority;
    int16_t workerPollTimeoutMs;
    int16_t workerStartCpuId;
    uint16_t linkSendQueueSize;
    uint16_t keepaliveIdleTime;
    uint16_t keepaliveProbeTimes;
    uint16_t keepaliveProbeInterval;
    int32_t reusePort;
    int32_t enableListener;
    int16_t magic;
    int16_t version;
    uint32_t maxWorldSize;
} AccTcpServerOptions;

typedef struct AccTlsOption {
    int32_t enableTls;
    char packagePath[512];
    char caPath[512];
    char crlPath[512];
    char certPath[512];
    char keyPath[512];
    char keyPassPath[512];
    char decrypterLibPath[512];
} AccTlsOption;

typedef int32_t (*AccDecryptFn)(const char *cipherText, size_t cipherTextLen, char *plainText,
                                size_t plainTextLen);
typedef int32_t (*AccNewLinkFn)(const AccConnReq *req, AccTcpLink *link, void *userData);
typedef int32_t (*AccNewReqFn)(const AccMsgHeader *hdr, const void *data, uint32_t dataLen, AccTcpLink *link,
                               void *userData);
typedef int32_t (*AccReqSentFn)(int32_t result, const AccMsgHeader *hdr, AccDataBuffer *cbCtx, void *userData);
typedef int32_t (*AccLinkBrokenFn)(AccTcpLink *link, void *userData);

#ifdef __cplusplus
}
#endif

#endif /* ACC_CAPI_TYPES_H */
