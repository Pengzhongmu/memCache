/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

#include <algorithm>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

static std::map<std::string, std::string> g_storage;
static std::mutex g_storage_mutex;

static std::vector<void *> g_allocated;
static std::mutex g_allocated_mutex;

extern "C" int32_t UbsioKvCacheInit(int32_t deviceId, uint64_t ssdSize)
{
    (void)deviceId;
    (void)ssdSize;
    return 0;
}

extern "C" int32_t UbsioKvCachePut(const char *key, void *buf, size_t length, uint32_t flags)
{
    (void)flags;
    if (key == nullptr || buf == nullptr) {
        return -1;
    }

    std::lock_guard<std::mutex> lock(g_storage_mutex);
    g_storage[std::string(key)] = std::string(static_cast<char *>(buf), length);
    return 0;
}

extern "C" int32_t UbsioKvCacheGet(const char *key, void *buf, size_t length, uint32_t flags)
{
    (void)flags;
    if (key == nullptr || buf == nullptr) {
        return -1;
    }

    std::lock_guard<std::mutex> lock(g_storage_mutex);
    auto it = g_storage.find(std::string(key));
    if (it == g_storage.end()) {
        return -1;
    }
    if (it->second.size() > length) {
        return -1;
    }
    std::memcpy(buf, it->second.c_str(), it->second.size());
    return 0;
}

extern "C" bool UbsioKvCacheExist(const char *key, uint32_t flags)
{
    (void)flags;
    if (key == nullptr) {
        return false;
    }

    std::lock_guard<std::mutex> lock(g_storage_mutex);
    return g_storage.find(std::string(key)) != g_storage.end();
}

extern "C" int32_t UbsioKvCacheDelete(const char *key, uint32_t flags)
{
    (void)flags;
    if (key == nullptr) {
        return -1;
    }

    std::lock_guard<std::mutex> lock(g_storage_mutex);
    return g_storage.erase(std::string(key)) > 0 ? 0 : -1;
}

extern "C" int32_t UbsioKvCacheGetLength(const char *key, size_t *length, uint32_t flags)
{
    (void)flags;
    if (key == nullptr || length == nullptr) {
        return -1;
    }

    std::lock_guard<std::mutex> lock(g_storage_mutex);
    auto it = g_storage.find(std::string(key));
    if (it == g_storage.end()) {
        return -1;
    }
    *length = it->second.size();
    return 0;
}

extern "C" int32_t UbsioKvCacheBatchPut(const char **keys, uint32_t keys_count, void **bufs,
                                         size_t *lengths, int *results, uint32_t flags)
{
    (void)flags;
    if (keys == nullptr || bufs == nullptr || lengths == nullptr || results == nullptr) {
        return -1;
    }

    std::lock_guard<std::mutex> lock(g_storage_mutex);
    for (uint32_t i = 0; i < keys_count; ++i) {
        if (keys[i] == nullptr || bufs[i] == nullptr) {
            results[i] = -1;
            continue;
        }
        g_storage[std::string(keys[i])] = std::string(static_cast<char *>(bufs[i]), lengths[i]);
        results[i] = 0;
    }
    return 0;
}

extern "C" int32_t UbsioKvCacheBatchGet(const char **keys, uint32_t keys_count, void **bufs,
                                         size_t *lengths, int *results, uint32_t flags)
{
    (void)flags;
    if (keys == nullptr || bufs == nullptr || lengths == nullptr || results == nullptr) {
        return -1;
    }

    std::lock_guard<std::mutex> storage_lock(g_storage_mutex);
    for (uint32_t i = 0; i < keys_count; ++i) {
        if (keys[i] == nullptr) {
            results[i] = -1;
            continue;
        }

        auto it = g_storage.find(std::string(keys[i]));
        if (it == g_storage.end()) {
            results[i] = -1;
            continue;
        }

        void *buf = std::malloc(it->second.size() + 1);
        if (buf == nullptr) {
            results[i] = -1;
            continue;
        }

        std::memcpy(buf, it->second.c_str(), it->second.size());
        static_cast<char *>(buf)[it->second.size()] = '\0';

        {
            std::lock_guard<std::mutex> buf_lock(g_allocated_mutex);
            g_allocated.push_back(buf);
        }

        bufs[i] = buf;
        lengths[i] = it->second.size();
        results[i] = 0;
    }
    return 0;
}

extern "C" int32_t UbsioKvCacheBatchGetDirect(const char **keys, uint32_t keys_count, void ***bufs,
                                               size_t **lengths, uint32_t lengths_rows, uint32_t lengths_cols,
                                               int *results, uint32_t flags)
{
    (void)flags;
    (void)bufs;
    (void)lengths;
    (void)lengths_rows;
    (void)lengths_cols;
    if (keys == nullptr || results == nullptr) {
        return -1;
    }

    for (uint32_t i = 0; i < keys_count; ++i) {
        results[i] = 0;
    }
    return 0;
}

extern "C" int32_t UbsioKvCacheBatchExist(const char **keys, uint32_t keys_count,
                                           bool *results, uint32_t flags)
{
    (void)flags;
    if (keys == nullptr || results == nullptr) {
        return -1;
    }

    std::lock_guard<std::mutex> lock(g_storage_mutex);
    for (uint32_t i = 0; i < keys_count; ++i) {
        if (keys[i] == nullptr) {
            results[i] = false;
            continue;
        }
        results[i] = (g_storage.find(std::string(keys[i])) != g_storage.end());
    }
    return 0;
}

extern "C" int32_t UbsioKvCacheBatchDelete(const char **keys, uint32_t keys_count,
                                            int32_t *results, uint32_t flags)
{
    (void)flags;
    if (keys == nullptr || results == nullptr) {
        return -1;
    }

    std::lock_guard<std::mutex> lock(g_storage_mutex);
    for (uint32_t i = 0; i < keys_count; ++i) {
        if (keys[i] == nullptr) {
            results[i] = -1;
            continue;
        }
        results[i] = (g_storage.erase(std::string(keys[i])) > 0) ? 0 : -1;
    }
    return 0;
}

extern "C" int32_t UbsioKvCacheBatchGetLength(const char **keys, uint32_t keys_count,
                                               size_t *lengths, int32_t *results, uint32_t flags)
{
    (void)flags;
    if (keys == nullptr || lengths == nullptr || results == nullptr) {
        return -1;
    }

    std::lock_guard<std::mutex> lock(g_storage_mutex);
    for (uint32_t i = 0; i < keys_count; ++i) {
        if (keys[i] == nullptr) {
            results[i] = -1;
            continue;
        }

        auto it = g_storage.find(std::string(keys[i]));
        if (it == g_storage.end()) {
            results[i] = -1;
            continue;
        }
        lengths[i] = it->second.size();
        results[i] = 0;
    }
    return 0;
}

extern "C" int32_t UbsioKvCacheBatchFree(void **bufs, uint32_t keys_count)
{
    if (bufs == nullptr) {
        return -1;
    }

    std::lock_guard<std::mutex> lock(g_allocated_mutex);
    for (uint32_t i = 0; i < keys_count; ++i) {
        if (bufs[i] != nullptr) {
            std::free(bufs[i]);

            auto it = std::find(g_allocated.begin(), g_allocated.end(), bufs[i]);
            if (it != g_allocated.end()) {
                g_allocated.erase(it);
            }
        }
    }
    return 0;
}
