/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 *
 * memcache 侧精简版：仅保留与 UT mock / 配置解析相关的 smem 顶层 C 声明。
 * 运行时 BM/ConfigStore 请使用 MFSmemApi + libmf_smem.so（dlopen），勿依赖此头中的实现。
 */
#ifndef __MEMFABRIC_SMEM_H__
#define __MEMFABRIC_SMEM_H__

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 与 MF src/smem/include/host/smem.h 一致：smem_bm_copy / batch 的 flags 位 */
#define ASYNC_COPY_FLAG    (1UL << (0))
#define COPY_EXTEND_FLAG   (1UL << (1))

int32_t smem_init(uint32_t flags);
int32_t smem_set_extern_logger(void (*func)(int level, const char *msg));
int32_t smem_set_log_level(int level);
void smem_uninit(void);
const char *smem_get_last_err_msg(void);
const char *smem_get_and_clear_last_err_msg(void);

#ifdef __cplusplus
}
#endif

#endif /* __MEMFABRIC_SMEM_H__ */
