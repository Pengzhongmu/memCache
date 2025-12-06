#include <iostream>
#include <string>
#include <cstdlib>       // for atoi / strtol
#include <cctype>         // for isdigit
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
    std::cout.flush();     // ✅ 关键：强制刷新
    std::cin.sync();         // ✅ 可选：清除输入缓冲（部分平台支持）
    std::cout << ">> ";
}

int main() {
    set_process_nice(-10);
    std::string line;
    std::cout << "Welcome to KV Store CLI. Enter commands:\n"
              << "  put <size> <keys_per_thread> <threads>\n"
              << "  get <size> <keys_per_thread> <threads>\n"
              << "  quit\n"
              << ">> ";

    MmcacheStore *store = new MmcacheStore();
    if (!store) {
        LOG_ERROR("Failed to create MmcacheStore instance.");
        return 0;
    }

    int ret = store->Init(7); // 默认使用设备0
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
        int size = 0;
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