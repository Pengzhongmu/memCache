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

#include <bits/fs_fwd.h>
#include <sys/mman.h>
#include <unistd.h>
#include <cassert>
#include <iostream>
#include <cstring>
#include <sstream>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iomanip>
#include <iostream>
// test_fork_random_sleep.cpp
#include <iostream>
#include <vector>
#include <unistd.h>
#include <sys/wait.h>
#include <random>
#include <cstdlib>
#include <ctime>
#include <random>
#include <signal.h>
#include "mmcache.h"

using namespace ock::mmc;
#define TLOG_INFO(msg)  std::cout << __FILE__ << ":" << __LINE__ << "[INFO]" << msg << std::endl
#define TLOG_ERROR(msg) std::cout << __FILE__ << ":" << __LINE__ << "[ERROR]" << msg << std::endl
namespace ock::mmc::cpp::test {
constexpr auto DEFAULT_KEY = "test1";
constexpr size_t BUFFER_SIZE = 2ULL * 1024 * 1024; // 2MB
constexpr uint64_t FNV_OFFSET_BASIS = 14695981039346656037ULL;
constexpr uint64_t FNV_PRIME = 1099511628211ULL;

class MemoryManager {
public:
    explicit MemoryManager(const size_t size) : size_(size), data_(std::malloc(size))
    {
        if (!data_) {
            throw std::bad_alloc();
        }
        initializeWithPattern();
    }

    ~MemoryManager()
    {
        if (data_) {
            std::free(data_);
        }
    }

    MemoryManager(const MemoryManager &) = delete;
    MemoryManager &operator=(const MemoryManager &) = delete;

    MemoryManager(MemoryManager &&other) noexcept : size_(other.size_), data_(other.data_)
    {
        other.data_ = nullptr;
        other.size_ = 0;
    }

    MemoryManager &operator=(MemoryManager &&other) noexcept
    {
        if (this != &other) {
            if (data_) {
                std::free(data_);
            }
            size_ = other.size_;
            data_ = other.data_;
            other.data_ = nullptr;
            other.size_ = 0;
        }
        return *this;
    }

    void *get() const
    {
        return data_;
    }
    size_t size() const
    {
        return size_;
    }

private:
    void initializeWithPattern() const
    {
        auto *memory = static_cast<uint8_t *>(data_);
        for (size_t i = 0; i < size_; ++i) {
            memory[i] = i % std::numeric_limits<uint8_t>::max();
        }
    }

    size_t size_;
    void *data_;
};

class FNVHashCalculator {
public:
    static uint64_t calculate(const MemoryManager &memory)
    {
        const auto data = memory.get();
        const auto size = memory.size();
        if (data == nullptr || size == 0) {
            return 0;
        }
        const auto *blocks = static_cast<const uint64_t *>(data);
        const size_t block_count = size / sizeof(uint64_t);
        uint64_t hash = FNV_OFFSET_BASIS;

        for (size_t i = 0; i < block_count; ++i) {
            hash ^= blocks[i];
            hash *= FNV_PRIME;
        }

        const uint8_t *tail = static_cast<const uint8_t *>(data) + block_count * sizeof(uint64_t);
        const size_t remaining_bytes = size % sizeof(uint64_t);

        for (size_t i = 0; i < remaining_bytes; ++i) {
            hash ^= static_cast<uint64_t>(tail[i]);
            hash *= FNV_PRIME;
        }
        return hash;
    }
};

class StoreOperator {
public:
    StoreOperator(std::shared_ptr<ObjectStore> store, const size_t buffer_size)
        : store_(std::move(store)), buffer_size_(buffer_size), put_buffer_(buffer_size), get_buffer_(buffer_size),
          put_hash_value_(FNVHashCalculator::calculate(put_buffer_))
    {
        TLOG_INFO("Initialized with put hash value: " << put_hash_value_);
    }

    bool performOperation() const
    {
        std::string operation;
        std::string key;

        std::cin >> operation;
        if (operation == "exit") {
            return true;
        }

        std::cin >> key;
        if (key.empty()) {
            TLOG_INFO("Error: Key cannot be empty");
            return false;
        }

        if (operation == "get") {
            handleGet(key);
        } else if (operation == "remove") {
            handleRemove(key);
        } else if (operation == "put") {
            handlePut(key);
        } else {
            TLOG_INFO("Error: Unknown operation: " << operation);
            printUsage();
        }

        return false;
    }

    void initializeDefaultData()
    {
        TLOG_INFO("Checking if key exists: " << DEFAULT_KEY);

        if (store_->IsExist(DEFAULT_KEY) == 0) {
            const int result = store_->PutFrom(DEFAULT_KEY, put_buffer_.get(), buffer_size_);
            TLOG_INFO("Initial PutFrom result: " << result);
            if (result != 0) {
                throw std::runtime_error("Failed to put initial data");
            }
        }

        const auto batch_result = store_->BatchPutFrom({"kBatchPutFrom"}, {put_buffer_.get()}, {buffer_size_});
        TLOG_INFO("BatchPutFrom result: " << batch_result[0]);
        store_->Remove("kBatchPutFrom");

        if (store_->IsExist(DEFAULT_KEY) != 0) {
            verifyRetrievedData(DEFAULT_KEY);
        }
    }

    uint64_t getHashValue() const
    {
        return put_hash_value_;
    }

private:
    void handleGet(const std::string &key) const
    {
        TLOG_INFO("Checking existence for key: " << key);
        if (store_->IsExist(key) != 0) {
            const int result = store_->GetInto(key, get_buffer_.get(), buffer_size_);
            TLOG_INFO("GetInto result: " << result);

            if (result == 0) {
                verifyRetrievedData(key);
            }
        } else {
            TLOG_INFO("Key does not exist: " << key);
        }
    }

    void handleRemove(const std::string &key) const
    {
        const int result = store_->Remove(key);
        TLOG_INFO("Remove result: " << result << " for key: " << key);
    }

    void handlePut(const std::string &key) const
    {
        int replica_num = 1;
        if (!(std::cin >> replica_num)) {
            TLOG_INFO("Error: Invalid replica number");
            std::cin.clear();
            std::cin.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
            return;
        }

        ReplicateConfig replicate_config{};
        replicate_config.replicaNum = replica_num;

        const int result = store_->PutFrom(key, put_buffer_.get(), buffer_size_, 3, replicate_config);
        TLOG_INFO("PutFrom result: " << result << ", key: " << key << ", replicas: " << replicate_config.replicaNum);
    }

    void verifyRetrievedData(const std::string &key) const
    {
        const uint64_t retrieved_hash = FNVHashCalculator::calculate(get_buffer_);
        TLOG_INFO("Retrieved data hash for key " << key << ": " << retrieved_hash);

        if (retrieved_hash != put_hash_value_) {
            TLOG_INFO("Error: Hash mismatch for key " << key << ". Expected: " << put_hash_value_
                                                      << ", Got: " << retrieved_hash);
            throw std::runtime_error("Data verification failed");
        }
    }

    static void printUsage()
    {
        TLOG_INFO(  "Available operations:\n"
                  << "  get <key>     - Retrieve data for key\n"
                  << "  put <key> <replicas> - Store data with replication\n"
                  << "  remove <key>  - Remove data for key\n"
                  << "  exit          - Exit program\n");
    }

    std::shared_ptr<ObjectStore> store_;
    size_t buffer_size_;
    MemoryManager put_buffer_;
    MemoryManager get_buffer_;
    uint64_t put_hash_value_;
};
static std::shared_ptr<ObjectStore> g_store{nullptr};

void SignalInterruptHandler(int signal)
{
    TLOG_INFO("Received exit signal[" << signal << "]");
    if (g_store) {
        g_store->TearDown();
    }
}

void RegisterSignal()
{
    const sighandler_t oldIntHandler = signal(SIGINT, SignalInterruptHandler);
    if (oldIntHandler == SIG_ERR) {
        TLOG_INFO("Register SIGINT handler failed");
    }

    const sighandler_t oldTermHandler = signal(SIGTERM, SignalInterruptHandler);
    if (oldTermHandler == SIG_ERR) {
        TLOG_INFO("Register SIGTERM handler failed");
    }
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
        TLOG_INFO( "no device finded npu-smi info." );
        return {"0"};
    }

    return outputLines;
}
} // namespace ock::mmc::cpp::test

using namespace ock::mmc::cpp::test;

void worker(int index)
{
    for (int i = 0; i < 5; ++i) {
        pid_t pid = getpid();
        // 使用线程局部或进程局部的随机数生成器
        // 注意：每个子进程地址空间独立，所以安全
        std::random_device rd;
        std::mt19937 gen(rd());
        std::uniform_int_distribution<int> dis(1, 10);
        int sleep_time = dis(gen);

        // 输出信息（注意：多进程下 cout 可能交错，但通常可读）
        TLOG_INFO("Worker " << index << ": PID = " << pid << ", will sleep for " << sleep_time << " seconds\n");
        const auto store = ObjectStore::CreateObjectStore();
        auto initCode = store->Init(index);
        auto k = std::to_string(index) + "_" + std::to_string(pid);
        auto putCode = store->PutFrom(k, k.data(), k.size());
        // sleep 指定秒数（POSIX）
        sleep(static_cast<unsigned int>(sleep_time));
        TLOG_INFO("Worker " << index << " (PID " << pid << ") exiting after " << sleep_time << "s"
                            << ", initCode=" << initCode << ", putCode=" << putCode);
        if (initCode || putCode) {
            _exit(0);
        }
    }
    // 子进程直接 exit，避免返回主函数
    _exit(0);
}

int mainFork(int argc, char *argv[])
{
    if (argc < 2) {
        TLOG_INFO("Usage: " << argv[0] << " <number_of_processes>\n");
        return 1;
    }

    int n = std::atoi(argv[1]);
    if (n <= 0) {
        TLOG_INFO("Error: Number of processes must be positive\n");
        return 1;
    }

    TLOG_INFO("Starting " << n << " worker processes with random sleep (1-10s)...\n");

    std::vector<pid_t> child_pids;
    child_pids.reserve(n);

    // 创建 n 个子进程
    for (int i = 0; i < n; ++i) {
        pid_t pid = fork();
        if (pid == -1) {
            perror("fork failed");
            // 清理已创建的子进程
            for (pid_t p : child_pids) {
                kill(p, SIGTERM);
            }
            return 1;
        } else if (pid == 0) {
            // 子进程：执行 worker 并退出
            worker(i);
            // 不应该到达这里
            _exit(1);
        } else {
            // 父进程：记录子进程 PID
            child_pids.push_back(pid);
        }
    }

    // 父进程：等待所有子进程结束
    for (pid_t pid : child_pids) {
        int status;
        waitpid(pid, &status, 0);
        // 可选：检查退出状态
        // if (WIFEXITED(status)) { ... }
    }

    TLOG_INFO("All processes completed.\n");
    return 0;
}

int main(int argc, char *argv[])
{
    if (argc > 2) {
        return mainFork(argc, argv);
    }
    try {
        (void)argc;
        (void)argv;
        auto list = executeCmd("npu-smi info | grep 'No running processes'");
        for (const auto &line : list) {
            TLOG_INFO(line);
        }
        uint32_t device_id = 0;
        for (int i = list.size(); i > 0; --i) {
            auto it =
                std::find_if(list[i - 1].begin(), list[i - 1].end(), [](const char c) { return std::isdigit(c); });
            uint32_t tmp = std::stoul(std::string(1, *it));
            if (tmp > 0) {
                TLOG_INFO("change device id to " << tmp);
                device_id = tmp;
                break;
            }
        }
        device_id = std::strtoull(argv[1], nullptr, 10);
        const auto store = ObjectStore::CreateObjectStore();
        if (!store) {
            TLOG_INFO("Error: Failed to create object store");
            return -1;
        }
        g_store = store;
        if (store->Init(device_id) != 0) {
            TLOG_INFO("Error: Failed to initialize MMC Store");
            return -1;
        }
        StoreOperator operator_(store, BUFFER_SIZE);
        operator_.initializeDefaultData();

        TLOG_INFO("Store operations ready. Type 'exit' to quit.\n");
        while (!operator_.performOperation()) {}

        TLOG_INFO(  "Exiting program." );
        SignalInterruptHandler(0);
        return 0;
    } catch (const std::bad_alloc &) {
        TLOG_INFO("Error: Memory allocation failed");
    } catch (const std::exception &e) {
        TLOG_INFO("Error: " << e.what());
    } catch (...) {
        TLOG_INFO("Error: Unknown exception occurred");
    }
    SignalInterruptHandler(0);
    return -1;
}