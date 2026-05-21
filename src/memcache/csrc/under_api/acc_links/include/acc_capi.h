/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemFabric_Hybrid is licensed under Mulan PSL v2.
 *
 * Stable C ABI exported by libacc_tcp_net.so for dlopen callers (e.g. MemCache).
 */
#ifndef ACC_CAPI_H
#define ACC_CAPI_H

#include "acc_capi_types.h"

#ifdef __cplusplus
extern "C" {
#endif

AccTcpServer *acc_tcp_server_create(void);
void acc_tcp_server_destroy(AccTcpServer *srv);

int32_t acc_tcp_server_load_dynamic_lib(AccTcpServer *srv, const char *dynLibPath);
int32_t acc_tcp_server_register_decrypt_handler(AccTcpServer *srv, AccDecryptFn fn);

int32_t acc_tcp_server_register_new_link(AccTcpServer *srv, AccNewLinkFn cb, void *userData);
int32_t acc_tcp_server_register_new_request(AccTcpServer *srv, int16_t msgType, AccNewReqFn cb, void *userData);
int32_t acc_tcp_server_register_request_sent(AccTcpServer *srv, int16_t msgType, AccReqSentFn cb, void *userData);
int32_t acc_tcp_server_register_link_broken(AccTcpServer *srv, AccLinkBrokenFn cb, void *userData);

int32_t acc_tcp_server_start(AccTcpServer *srv, const AccTcpServerOptions *opt, const AccTlsOption *tls);
void acc_tcp_server_stop(AccTcpServer *srv);

int32_t acc_tcp_server_connect_peer(AccTcpServer *srv, const char *peerIp, uint16_t port, const AccConnReq *req,
                                    uint32_t maxRetry, AccTcpLink **outLink);

void acc_tcp_link_ref(AccTcpLink *link);
void acc_tcp_link_unref(AccTcpLink *link);
uint32_t acc_tcp_link_id(const AccTcpLink *link);
void acc_tcp_link_set_upctx(AccTcpLink *link, uint64_t ctx);
uint64_t acc_tcp_link_get_upctx(const AccTcpLink *link);
int32_t acc_tcp_link_nonblock_send(AccTcpLink *link, int16_t msgType, int16_t opCode, uint32_t seqNo,
                                   AccDataBuffer *data, AccDataBuffer *cbCtx);
int32_t acc_tcp_link_reply_to_request(AccTcpLink *link, const AccMsgHeader *reqHdr, int16_t responseResult,
                                      AccDataBuffer *body);

AccDataBuffer *acc_databuf_create_alloc(uint32_t memSize);
void acc_databuf_unref(AccDataBuffer *buf);
int32_t acc_databuf_alloc_if_need(AccDataBuffer *buf, uint32_t newSize);
void *acc_databuf_data_ptr(AccDataBuffer *buf);
uint32_t acc_databuf_data_len(const AccDataBuffer *buf);
void acc_databuf_set_data_size(AccDataBuffer *buf, uint32_t size);

void acc_tls_util_close_lib(void);
AccDecryptFn acc_tls_util_default_decrypter(void);
AccDecryptFn acc_tls_util_load_decrypt_function(const char *decrypterLibPath);

#ifdef __cplusplus
}
#endif

#endif /* ACC_CAPI_H */
