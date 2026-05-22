/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 *
 * UT 专用：mock_smem.cpp 实现的 smem_* C 符号声明（供 dlopen(nullptr) 解析）。
 */
#ifndef UT_SMEM_MOCK_API_H
#define UT_SMEM_MOCK_API_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int32_t smem_init(uint32_t flags);
int32_t smem_set_extern_logger(void (*func)(int level, const char *msg));
int32_t smem_set_log_level(int level);
void smem_uninit(void);
const char *smem_get_last_err_msg(void);
const char *smem_get_and_clear_last_err_msg(void);

#ifdef __cplusplus
}
#endif

#endif /* UT_SMEM_MOCK_API_H */
