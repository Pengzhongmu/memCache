/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemFabric_Hybrid is licensed under Mulan PSL v2.
 *
 * Stable C ABI for memcache to drive AccTcpServer / AccTcpLinkComplex / AccDataBuffer via dlopen.
 */
#ifndef MF_ACC_CAPI_H
#define MF_ACC_CAPI_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct mf_acc_server mf_acc_server_t;
typedef struct mf_acc_link mf_acc_link_t;
typedef struct mf_acc_databuf mf_acc_databuf_t;

typedef struct mf_acc_conn_req {
    int16_t magic;
    int16_t version;
    int8_t reconnect;
    int8_t reserved[3];
    uint64_t rank_id;
} mf_acc_conn_req_t;

typedef struct mf_acc_msg_header {
    int16_t type;
    int16_t result;
    uint32_t body_len;
    uint32_t seq_no;
    uint32_t crc;
} mf_acc_msg_header_t;

typedef struct mf_acc_server_options {
    char listen_ip[256];
    uint16_t listen_port;
    uint16_t worker_count;
    int16_t worker_thread_priority;
    int16_t worker_poll_timeout_ms;
    int16_t worker_start_cpu_id;
    uint16_t link_send_queue_size;
    uint16_t keepalive_idle_time;
    uint16_t keepalive_probe_times;
    uint16_t keepalive_probe_interval;
    int32_t reuse_port;     /* bool as int */
    int32_t enable_listener; /* bool as int */
    int16_t magic;
    int16_t version;
    uint32_t max_world_size;
} mf_acc_server_options_t;

typedef struct mf_acc_tls_options {
    int32_t enable_tls;
    char package_path[512];
    char ca_path[512];
    char crl_path[512];
    char cert_path[512];
    char key_path[512];
    char key_pass_path[512];
    char decrypter_lib_path[512];
} mf_acc_tls_options_t;

typedef int32_t (*mf_acc_decrypt_fn)(const char *cipher_text, size_t cipher_text_len, char *plain_text,
                                     size_t plain_text_len);

typedef int32_t (*mf_acc_new_link_cb)(const mf_acc_conn_req_t *req, mf_acc_link_t *link, void *user_data);
typedef int32_t (*mf_acc_new_req_cb)(const mf_acc_msg_header_t *hdr, const void *data, uint32_t data_len,
                                     mf_acc_link_t *link, void *user_data);
typedef int32_t (*mf_acc_req_sent_cb)(int32_t result, const mf_acc_msg_header_t *hdr, mf_acc_databuf_t *cb_ctx,
                                      void *user_data);
typedef int32_t (*mf_acc_link_broken_cb)(mf_acc_link_t *link, void *user_data);

mf_acc_server_t *mf_acc_server_create(void);
void mf_acc_server_destroy(mf_acc_server_t *srv);

int32_t mf_acc_server_load_dynamic_lib(mf_acc_server_t *srv, const char *dyn_lib_path);
int32_t mf_acc_server_register_decrypt_handler(mf_acc_server_t *srv, mf_acc_decrypt_fn fn);

int32_t mf_acc_server_register_new_link(mf_acc_server_t *srv, mf_acc_new_link_cb cb, void *user_data);
int32_t mf_acc_server_register_new_request(mf_acc_server_t *srv, int16_t msg_type, mf_acc_new_req_cb cb,
                                           void *user_data);
int32_t mf_acc_server_register_request_sent(mf_acc_server_t *srv, int16_t msg_type, mf_acc_req_sent_cb cb,
                                            void *user_data);
int32_t mf_acc_server_register_link_broken(mf_acc_server_t *srv, mf_acc_link_broken_cb cb, void *user_data);

int32_t mf_acc_server_start(mf_acc_server_t *srv, const mf_acc_server_options_t *opt,
                            const mf_acc_tls_options_t *tls);
void mf_acc_server_stop(mf_acc_server_t *srv);

int32_t mf_acc_server_connect_peer(mf_acc_server_t *srv, const char *peer_ip, uint16_t port,
                                   const mf_acc_conn_req_t *req, uint32_t max_retry, mf_acc_link_t **out_link);

void mf_acc_link_ref(mf_acc_link_t *link);
void mf_acc_link_unref(mf_acc_link_t *link);
uint32_t mf_acc_link_id(const mf_acc_link_t *link);
void mf_acc_link_set_upctx(mf_acc_link_t *link, uint64_t ctx);
uint64_t mf_acc_link_get_upctx(const mf_acc_link_t *link);
int32_t mf_acc_link_nonblock_send(mf_acc_link_t *link, int16_t msg_type, int16_t op_code, uint32_t seq_no,
                                  mf_acc_databuf_t *data, mf_acc_databuf_t *cb_ctx);

/** Reply to an incoming request (mirrors AccTcpRequestContext::Reply). body must be non-NULL. */
int32_t mf_acc_link_reply_to_request(mf_acc_link_t *link, const mf_acc_msg_header_t *req_hdr, int16_t response_result,
                                     mf_acc_databuf_t *body);

mf_acc_databuf_t *mf_acc_databuf_create_alloc(uint32_t mem_size);
mf_acc_databuf_t *mf_acc_databuf_create_view(const void *data, uint32_t size);
void mf_acc_databuf_unref(mf_acc_databuf_t *buf);
int32_t mf_acc_databuf_alloc_if_need(mf_acc_databuf_t *buf, uint32_t new_size);
void *mf_acc_databuf_data_ptr(mf_acc_databuf_t *buf);
uint32_t mf_acc_databuf_data_len(const mf_acc_databuf_t *buf);
void mf_acc_databuf_set_data_size(mf_acc_databuf_t *buf, uint32_t size);

void mf_tls_util_close_lib(void);
mf_acc_decrypt_fn mf_tls_util_default_decrypter(void);
mf_acc_decrypt_fn mf_tls_util_load_decrypt_function(const char *decrypter_lib_path);

#ifdef __cplusplus
}
#endif

#endif /* MF_ACC_CAPI_H */
