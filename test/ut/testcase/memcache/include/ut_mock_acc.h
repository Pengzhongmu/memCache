/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 *
 * UT：等待 mock_mf_acc 异步 link-broken 通知结束，避免用例间竞态/UAF。
 */
#ifndef UT_MOCK_ACC_H
#define UT_MOCK_ACC_H

#ifdef __cplusplus
extern "C" {
#endif

void mock_acc_ut_drain_notifications(void);
void mock_acc_ut_drain_notifications_strict(void);
void mock_acc_ut_purge_stale_acc_links(void);
void mock_acc_ut_retry_broken_links(void);

#ifdef __cplusplus
}
#endif

#endif /* UT_MOCK_ACC_H */
