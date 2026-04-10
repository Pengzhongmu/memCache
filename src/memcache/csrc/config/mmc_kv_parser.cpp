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

#include "mmc_kv_parser.h"

#include <linux/limits.h>

#include "mf_file_util.h"
#include "mmc_functions.h"
#include "common/mmc_functions.h"

namespace ock {
namespace mmc {

constexpr int MAX_CONF_FILE_SIZE = 10485760; // 10MB
constexpr int MAX_LINE_NUMBER = 10000;
constexpr uint32_t MAX_LINE_LENGTH = 4096;

KVParser::KVParser() = default;
KVParser::~KVParser()
{
    {
        GUARD(&lock_, lock_);
        for (const auto val : items_) {
            const KvPair *p = val;
            SAFE_DELETE(p);
        }

        items_.clear();
        itemsIndex_.clear();
    }
}

Result KVParser::FromFile(const std::string &filePath)
{
    char path[PATH_MAX + 1] = {0};
    if (filePath.size() > PATH_MAX || realpath(filePath.c_str(), path) == nullptr) {
        MMC_LOG_ERROR("Config file path is invalid");
        return MMC_ERROR;
    }
    if (ValidatePathNotSymlink(filePath.c_str()) != MMC_OK) {
        MMC_LOG_ERROR("Config file path (" << filePath << ") is a symlink");
        return MMC_ERROR;
    }
    /* open file to read */
    if (!mf::FileUtil::CheckFileSize(path, MAX_CONF_FILE_SIZE)) {
        MMC_LOG_ERROR("Config file size exceeds 10 MB");
        return MMC_ERROR;
    }

    std::ifstream inConfFile(path);
    std::string strLine;
    Result res = MMC_OK;
    int count = 0;
    while (getline(inConfFile, strLine)) {
        res = ParseLine(strLine);
        if (res != MMC_OK) {
            MMC_LOG_ERROR("Parse config file failed");
            break;
        }
        count += 1;
        if (count > MAX_LINE_NUMBER) {
            MMC_LOG_ERROR("Number of lines in config file exceeds limit: " << MAX_LINE_NUMBER);
            res = MMC_ERROR;
            break;
        }
    }

    inConfFile.close();
    inConfFile.clear();

    return res;
}

Result KVParser::GetItem(const std::string &key, std::string &outValue)
{
    GUARD(&lock_, lock_);
    const auto iter = itemsIndex_.find(key);
    if (iter != itemsIndex_.end()) {
        if (iter->second >= items_.size()) {
            std::cerr << "index=" << iter->second << ", item_size=" << items_.size() << std::endl;
            return MMC_ERROR;
        }
        const auto itemPtr = items_.at(iter->second);
        if (itemPtr == nullptr) {
            return MMC_ERROR;
        }
        outValue = itemPtr->value;
        return MMC_OK;
    }
    return MMC_ERROR;
}

Result KVParser::SetItem(const std::string &key, const std::string &value)
{
    GUARD(&lock_, lock_);
    const auto iter = itemsIndex_.find(key);
    if (iter != itemsIndex_.end()) {
        std::cerr << "Key <" << key << "> in configuration file is repeated." << std::endl;
        return MMC_ERROR;
    }
    auto *kv = new (std::nothrow) KvPair();
    if (kv == nullptr) {
        std::cerr << "Parse lines in configuration file failed, maybe out of memory." << std::endl;
        return MMC_ERROR;
    }
    kv->name = key;
    kv->value = value;
    items_.push_back(kv);
    itemsIndex_.insert(std::make_pair(key, items_.size() - 1));
    if (gotKeys_.find(key) == gotKeys_.end()) {
        gotKeys_.insert(std::make_pair(key, true));
    }
    return MMC_OK;
}

uint32_t KVParser::Size()
{
    GUARD(&lock_, lock_);
    return items_.size();
}

void KVParser::GetI(const uint32_t index, std::string &outKey, std::string &outValue)
{
    GUARD(&lock_, lock_);
    if (index >= items_.size()) {
        return;
    }
    const auto itemPtr = items_.at(index);
    if (itemPtr == nullptr) {
        return;
    }
    outKey = itemPtr->name;
    outValue = itemPtr->value;
}

void KVParser::Dump()
{
    GUARD(&lock_, lock_);
    for (const auto val : items_) {
        const KvPair *p = val;
        if (p == nullptr) {
            continue;
        }
        printf("%s = %s\n", p->name.c_str(), p->value.c_str());
    }
}

bool KVParser::CheckSet(const std::vector<std::string> &keys)
{
    bool check = true;
    for (auto &item : keys) {
        if (gotKeys_.find(item) == gotKeys_.end()) {
            std::cerr << "Config item <" << item << "> is not set!" << std::endl;
            check = false;
        }
    }
    gotKeys_ = std::unordered_map<std::string, bool>();
    return check;
}

Result KVParser::ParseLine(std::string &strLine)
{
    strLine.erase(strLine.find_last_not_of('\r') + 1);
    OckTrimString(strLine);
    if (strLine.empty() || strLine.at(0) == '#') {
        return MMC_OK;
    }
    if (strLine.size() > MAX_LINE_LENGTH) {
        MMC_LOG_ERROR("Configuration file strLine is too long");
        return MMC_ERROR;
    }

    std::string::size_type equalDivPos = strLine.find('=');
    if (equalDivPos == std::string::npos) {
        return MMC_OK;
    }

    std::string strKey = strLine.substr(0, equalDivPos);
    std::string strValue = strLine.substr(equalDivPos + 1, strLine.size() - 1);
    OckTrimString(strKey);
    OckTrimString(strValue);

    if (strKey.empty()) {
        MMC_LOG_ERROR("Configuration item has empty key");
        return MMC_ERROR;
    }
    if (SetItem(strKey, strValue) != MMC_OK) {
        MMC_LOG_ERROR("Failed to set key <" << strKey << "> with value <" << strValue << ">");
        return MMC_ERROR;
    }

    return MMC_OK;
}

} // namespace mmc
} // namespace ock