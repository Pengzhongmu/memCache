/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemFabric_Hybrid is licensed under Mulan PSL v2.
 *
 * Stable C ABI for memcache (and other dlopen clients) to use ConfigStore / StoreFactory
 * without linking C++ symbols from libmf_smem.so at build time.
 */
#ifndef MF_SMEM_CS_CAPI_H
#define MF_SMEM_CS_CAPI_H

#include <stdint.h>
#include "smem_bm_def.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Opaque ConfigStore instance (internally ock::smem::StorePtr). */
typedef struct mf_cs_store mf_cs_store_t;

/** Same numeric values as ock::smem::StoreErrorCode::NOT_EXIST (-404). */
#define MF_CS_ERR_NOT_EXIST ((int32_t)-404)

void mf_cs_factory_set_tls_info(const smem_tls_config_t *tls);

/** Returns NULL on failure. Caller must mf_cs_store_unref when done. */
mf_cs_store_t *mf_cs_factory_create_store_by_url(const char *store_url, int32_t is_server);

void mf_cs_factory_destroy_store(const char *store_url);

void mf_cs_store_unref(mf_cs_store_t *store);

int32_t mf_cs_store_set(mf_cs_store_t *store, const char *key, const char *value);

/**
 * @param value_out  user buffer for UTF-8 string value (not necessarily NUL-terminated in store)
 * @param value_cap   capacity of value_out
 * @param value_len   optional; actual length written excluding trailing NUL
 */
int32_t mf_cs_store_get_str(mf_cs_store_t *store, const char *key, char *value_out, uint32_t value_cap,
                            uint32_t *value_len, int64_t timeout_ms);

int32_t mf_cs_store_remove(mf_cs_store_t *store, const char *key);

#ifdef __cplusplus
}
#endif

#endif /* MF_SMEM_CS_CAPI_H */
