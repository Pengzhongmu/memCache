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

#include <iostream>
#include <string>
#include <cstdlib>
#include <cctype>
#include <vector>
#include <thread>
#include <mutex>
#include <sstream>
#include "mmc_benchmark_common.h"

using namespace ock::mmc;

// 辅助函数：检查字符串是否为有效正整数
bool isPositiveInteger(const std::string& str) {
    if (str.empty()) return false;
    for (char c : str) {
        if (!std::isdigit(static_cast<unsigned char>(c))) {
            return false;
        }
    }
    return true;
}

void input_hint() {
    std::cout.flush();
    std::cin.sync();
    std::cout << ">> ";
}
static std::vector<std::string> executeCmd(const std::string &command)
{
    std::vector<std::string> outputLines;
    if (command.empty()) {
        throw std::invalid_argument("命令不能为空");
    }

    std::unique_ptr<FILE, decltype(&pclose)> pipe(popen(command.c_str(), "r"), pclose);
    if (!pipe) {
        throw std::runtime_error("无法执行命令: " + command);
    }

    char buffer[256U];
    while (fgets(buffer, sizeof(buffer), pipe.get()) != nullptr) {
        buffer[255U] = '\0';
        auto line = std::string(buffer);
        if (!line.empty()) {
            outputLines.push_back(line);
        }
    }

    int returnCode = pclose(pipe.release());
    if (returnCode != 0) {
        std::cerr << "no device finded npu-smi info." << std::endl << std::endl;
        return {"0"};
    }

    return outputLines;
}
int main() {
    auto list = executeCmd("npu-smi info | grep 'No running processes'");
    for (const auto &line : list) {
        std::cout << line << std::endl;
    }
    uint32_t device_id = 0;
    for (int i = list.size(); i > 0; --i) {
        auto it =
            std::find_if(list[i - 1].begin(), list[i - 1].end(), [](const char c) { return std::isdigit(c); });
        uint32_t tmp = std::stoul(std::string(1, *it));
        if (tmp > 0) {
            std::cout << "change device id to " << tmp << std::endl;
            device_id = tmp;
            break;
        }
    }
    TrySetProcessNice(-20);
    std::string line;
    std::cout << "Welcome to KV Store CLI. Enter commands:\n"
              << "  put <size> <keys_per_thread> <threads>\n"
              << "  get <size> <keys_per_thread> <threads>\n"
              << "  quit\n"
              << ">> ";

    auto *store = new (std::nothrow) MmcacheStore();
    if (!store) {
        LOG_ERROR("Failed to create MmcacheStore instance.");
        return 0;
    }

    const int ret = store->Init(device_id); // 默认使用设备0
    if (ret != 0) {
        LOG_ERROR("Failed to initialize MMCacheStore.");
        // delete store;
        return 0;
    }

    while (std::getline(std::cin, line)) {
        std::istringstream iss(line);
        std::string opType;
        if (!(iss >> opType)) {
            std::cout << "Invalid input. Try again.\n>> ";
            continue;
        }

        // 检查是否 quit
        if (opType == "quit" || opType == "QUIT" || opType == "q") {
            std::cout << "Goodbye!\n";
            break;
        }

        // 仅支持 put 和 get
        if (opType != "put" && opType != "get") {
            std::cerr << "Error: Unknown operation '" << opType
                      << "'. Supported: 'put', 'get', 'quit'.\n";
            input_hint();
            continue;
        }

        // 解析后续参数
        int keys_per_thread = 0;
        int num_threads = 0;
        std::string sizeStr;
        if (opType == "put") {
            std::string keysPerThreadStr, threadsStr;
            if (!(iss >> sizeStr >> keysPerThreadStr >> threadsStr)) {
                std::cerr << "Error: 'put' requires <size> <keys_per_thread> <threads>\n";
                input_hint();
                continue;
            }

            if (!isPositiveInteger(keysPerThreadStr)) {
                std::cerr << "Error: 'keys_per_thread' must be a positive integer.\n";
                input_hint();
                continue;
            }
            keys_per_thread = std::stoi(keysPerThreadStr);

            if (!isPositiveInteger(threadsStr)) {
                std::cerr << "Error: 'threads' must be a positive integer.\n";
                input_hint();
                continue;
            }
            num_threads = std::stoi(threadsStr);

        } else if (opType == "get") {
            std::string keysPerThreadStr, threadsStr;
            if (!(iss >> sizeStr >> keysPerThreadStr >> threadsStr)) {
                std::cerr << "Error: 'get' requires <keys_per_thread> <threads>\n";
                input_hint();
                continue;
            }

            if (!isPositiveInteger(keysPerThreadStr)) {
                std::cerr << "Error: 'keys_per_thread' must be a positive integer.\n";
                input_hint();
                continue;
            }
            keys_per_thread = std::stoi(keysPerThreadStr);

            if (!isPositiveInteger(threadsStr)) {
                std::cerr << "Error: 'threads' must be a positive integer.\n";
                input_hint();
                continue;
            }
            num_threads = std::stoi(threadsStr);
        }

        // 执行对应操作
        if (opType == "put") {
            gen(store, sizeStr, keys_per_thread, num_threads);
        } else if (opType == "get") {
            perf(store, sizeStr, keys_per_thread, num_threads);
        }

        // 提示继续输入
        input_hint();
    }

    return 0;
}