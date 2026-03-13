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
uint32_t g_deviceId = 0;
static std::shared_ptr<ObjectStore> g_store{nullptr};
uint64_t StrU64(const std::string &str)
{
    uint64_t val = 0;
    if (str.empty()) {
        return val;
    }

    if (str[0] == '-') {
        return val;
    }

    char *end = nullptr;
    errno = 0;

    unsigned long long result = std::strtoull(str.c_str(), &end, 10);

    if (end == str.c_str()) {
        return val;
    }

    while (*end != '\0' && std::isspace(*end)) {
        ++end;
    }
    if (*end != '\0') {
        return val;
    }

    if (errno == ERANGE || result > static_cast<unsigned long long>(std::numeric_limits<uint64_t>::max())) {
        return val;
    }

    val = static_cast<uint64_t>(result);
    return val;
}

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
    StoreOperator(const size_t buffer_size)
        : buffer_size_(buffer_size), put_buffer_(buffer_size), get_buffer_(buffer_size),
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
        } else if (operation == "init") {
            g_store = nullptr;
            g_store = ObjectStore::CreateObjectStore();
            if (!g_store) {
                TLOG_INFO("Error: Failed to create object store");
                return false;
            }
            if (g_store->Init(g_deviceId) != 0) {
                TLOG_INFO("Error: Failed to initialize MMC Store");
                return false;
            }
            if (g_store->IsExist(DEFAULT_KEY) == 0) {
                const int result = g_store->PutFrom(DEFAULT_KEY, put_buffer_.get(), buffer_size_);
                TLOG_INFO("Initial PutFrom result: " << result);
                if (result != 0) {
                    throw std::runtime_error("Failed to put initial data");
                }
            }
        } else if (operation == "uninit") {
            if (g_store->TearDown() != 0) {
                TLOG_INFO("Error: Failed to uninitialize MMC Store");
                return false;
            }
            g_store = nullptr;
        } else {
            TLOG_INFO("Error: Unknown operation: " << operation);
            printUsage();
        }

        return false;
    }

    void initializeDefaultData()
    {
        TLOG_INFO("Checking if key exists: " << DEFAULT_KEY);

        if (g_store->IsExist(DEFAULT_KEY) == 0) {
            const int result = g_store->PutFrom(DEFAULT_KEY, put_buffer_.get(), buffer_size_);
            TLOG_INFO("Initial PutFrom result: " << result);
            if (result != 0) {
                throw std::runtime_error("Failed to put initial data");
            }
        }

        const auto batch_result = g_store->BatchPutFrom({"kBatchPutFrom"}, {put_buffer_.get()}, {buffer_size_});
        TLOG_INFO("BatchPutFrom result: " << batch_result[0]);
        g_store->Remove("kBatchPutFrom");

        if (g_store->IsExist(DEFAULT_KEY) != 0) {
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
        if (g_store->IsExist(key) != 0) {
            const int result = g_store->GetInto(key, get_buffer_.get(), buffer_size_);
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
        const int result = g_store->Remove(key);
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

        const int result = g_store->PutFrom(key, put_buffer_.get(), buffer_size_, 3, replicate_config);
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

    size_t buffer_size_;
    MemoryManager put_buffer_;
    MemoryManager get_buffer_;
    uint64_t put_hash_value_;
};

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
using namespace ock::mmc;

// 生成随机 key
std::string GenerateRandomKey()
{
    static std::random_device rd;
    static std::mt19937 gen(rd());
    static std::uniform_int_distribution<> dis(100000, 999999);
    return "test_key_" + std::to_string(dis(gen));
}

// 安全退出宏
#define CHECK_RET(ret, msg)                                                               \
    do {                                                                                  \
        if ((ret) != 0) {                                                                 \
            std::cerr << "[ERROR] " << (msg) << ": return code = " << (ret) << std::endl; \
            exit(1);                                                                      \
        }                                                                                 \
    } while (0)

#define CHECK_VEC_RET(vec, msg)                                                                                       \
    do {                                                                                                              \
        for (size_t i = 0; i < (vec).size(); ++i) {                                                                   \
            if ((vec)[i]) {                                                                                           \
                std::cerr << "[ERROR] " << (msg) << " at index " << i << ": return code = " << (vec)[i] << std::endl; \
                exit(1);                                                                                              \
            }                                                                                                         \
        }                                                                                                             \
    } while (0)

int TestAllCppInterface(uint32_t id, uint64_t sleepAfterInit, uint64_t sleepBeforeDown)
{
    TLOG_INFO("TestAllCppInterface start, did=" << id << ", sleepAfterInit=" << sleepAfterInit
                                                << ", sleepBeforeDown=" << sleepBeforeDown);
    const size_t VALUE_SIZE = 12 * 1024 * 1024; // 12MB

    // Step 1: Create ObjectStore
    auto store = ObjectStore::CreateObjectStore();
    if (!store) {
        std::cerr << "[ERROR] CreateObjectStore failed" << std::endl;
        exit(1);
    }

    // Step 2: Init
    CHECK_RET(store->Init(id), "Init");
    sleep(sleepAfterInit);
    // Step 3: Allocate and register buffer
    void *buffer = std::aligned_alloc(4096, VALUE_SIZE); // 4K aligned
    if (!buffer) {
        std::cerr << "[ERROR] Failed to allocate 12MB buffer" << std::endl;
        exit(1);
    }
    std::memset(buffer, 0xAB, VALUE_SIZE); // 初始化数据

    // CHECK_RET(store->RegisterBuffer(buffer, VALUE_SIZE), "RegisterBuffer");

    // Step 4: Test PutFrom / GetInto
    std::string key1 = GenerateRandomKey() + std::to_string(id);
    CHECK_RET(store->PutFrom(key1, buffer, VALUE_SIZE), "PutFrom");

    void *get_buffer = std::aligned_alloc(4096, VALUE_SIZE);
    if (!get_buffer) {
        std::cerr << "[ERROR] Failed to allocate get buffer" << std::endl;
        exit(1);
    }
    CHECK_RET(store->GetInto(key1, get_buffer, VALUE_SIZE), "GetInto");
    if (std::memcmp(buffer, get_buffer, VALUE_SIZE) != 0) {
        std::cerr << "[ERROR] Data mismatch in GetInto" << std::endl;
        exit(1);
    }
    std::free(get_buffer);

    // Step 5: BatchPutFrom / BatchGetInto
    std::vector<std::string> keys = {GenerateRandomKey() + std::to_string(id),
                                     GenerateRandomKey() + std::to_string(id)};
    std::vector<void *> buffers = {buffer, buffer};
    std::vector<size_t> sizes = {VALUE_SIZE, VALUE_SIZE};

    auto batch_put_ret = store->BatchPutFrom(keys, buffers, sizes);
    CHECK_VEC_RET(batch_put_ret, "BatchPutFrom");

    std::vector<void *> get_buffers(2);
    get_buffers[0] = std::aligned_alloc(4096, VALUE_SIZE);
    get_buffers[1] = std::aligned_alloc(4096, VALUE_SIZE);
    if (!get_buffers[0] || !get_buffers[1]) {
        std::cerr << "[ERROR] Failed to allocate batch get buffers" << std::endl;
        exit(1);
    }
    std::vector<size_t> get_sizes = {VALUE_SIZE, VALUE_SIZE};
    auto batch_get_ret = store->BatchGetInto(keys, get_buffers, get_sizes);
    CHECK_VEC_RET(batch_get_ret, "BatchGetInto");

    for (int i = 0; i < 2; ++i) {
        if (std::memcmp(buffer, get_buffers[i], VALUE_SIZE) != 0) {
            std::cerr << "[ERROR] BatchGetInto data mismatch at index " << i << std::endl;
            exit(1);
        }
        std::free(get_buffers[i]);
    }

    // Step 6: Layers version (single)
    std::vector<void *> layer_buffers = {buffer};
    std::vector<size_t> layer_sizes = {VALUE_SIZE};
    std::string key2 = GenerateRandomKey();
    CHECK_RET(store->PutFromLayers(key2, layer_buffers, layer_sizes), "PutFromLayers");

    std::vector<void *> get_layer_buffers = {std::aligned_alloc(4096, VALUE_SIZE)};
    if (!get_layer_buffers[0]) {
        std::cerr << "[ERROR] Failed to allocate layer get buffer" << std::endl;
        exit(1);
    }
    std::vector<size_t> get_layer_sizes = {VALUE_SIZE};
    CHECK_RET(store->GetIntoLayers(key2, get_layer_buffers, get_layer_sizes), "GetIntoLayers");
    if (std::memcmp(buffer, get_layer_buffers[0], VALUE_SIZE) != 0) {
        std::cerr << "[ERROR] Data mismatch in GetIntoLayers" << std::endl;
        exit(1);
    }
    std::free(get_layer_buffers[0]);

    // Step 7: Batch Layers
    std::vector<std::string> layer_keys = {GenerateRandomKey(), GenerateRandomKey()};
    std::vector<std::vector<void *>> batch_layer_buffers = {{buffer}, {buffer}};
    std::vector<std::vector<size_t>> batch_layer_sizes = {{VALUE_SIZE}, {VALUE_SIZE}};

    auto batch_layer_put_ret = store->BatchPutFromLayers(layer_keys, batch_layer_buffers, batch_layer_sizes);
    CHECK_VEC_RET(batch_layer_put_ret, "BatchPutFromLayers");

    std::vector<std::vector<void *>> batch_get_layer_bufs = {{std::aligned_alloc(4096, VALUE_SIZE)},
                                                             {std::aligned_alloc(4096, VALUE_SIZE)}};
    if (!batch_get_layer_bufs[0][0] || !batch_get_layer_bufs[1][0]) {
        std::cerr << "[ERROR] Failed to allocate batch layer get buffers" << std::endl;
        exit(1);
    }
    std::vector<std::vector<size_t>> batch_get_layer_sizes = {{VALUE_SIZE}, {VALUE_SIZE}};
    auto batch_layer_get_ret = store->BatchGetIntoLayers(layer_keys, batch_get_layer_bufs, batch_get_layer_sizes);
    CHECK_VEC_RET(batch_layer_get_ret, "BatchGetIntoLayers");

    for (int i = 0; i < 2; ++i) {
        if (std::memcmp(buffer, batch_get_layer_bufs[i][0], VALUE_SIZE) != 0) {
            std::cerr << "[ERROR] BatchGetIntoLayers data mismatch at index " << i << std::endl;
            exit(1);
        }
        std::free(batch_get_layer_bufs[i][0]);
    }

    // Step 8: Existence check
    CHECK_RET(store->IsExist(key1) - 1, "IsExist should return 1");
    auto batch_exist = store->BatchIsExist({key1, keys[0], "non_exist_key"});
    if (batch_exist[0] != 1 || batch_exist[1] != 1 || batch_exist[2] != 0) {
        std::cerr << "[ERROR] BatchIsExist returned unexpected values" << std::endl;
        exit(1);
    }

    // Step 9: GetKeyInfo
    KeyInfo info1 = store->GetKeyInfo(key1);
    if (info1.Size() != VALUE_SIZE) {
        std::cerr << "[ERROR] GetKeyInfo size mismatch" << std::endl;
        exit(1);
    }
    auto batch_info = store->BatchGetKeyInfo({key1, keys[0]});
    if (batch_info[0].Size() != VALUE_SIZE || batch_info[1].Size() != VALUE_SIZE) {
        std::cerr << "[ERROR] BatchGetKeyInfo size mismatch" << std::endl;
        exit(1);
    }

    // Step 10: Remove
    CHECK_RET(store->Remove(key1), "Remove");
    CHECK_RET(store->BatchRemove(keys)[0], "BatchRemove");

    // Step 11: Unregister and cleanup
    // CHECK_RET(store->UnRegisterBuffer(buffer, VALUE_SIZE), "UnRegisterBuffer");
    std::free(buffer);

    // Step 12: TearDown
    sleep(sleepBeforeDown);
    CHECK_RET(store->TearDown(), "TearDown");

    TLOG_INFO("[SUCCESS] All interfaces tested successfully! did=" << id << ", sleepAfterInit=" << sleepAfterInit);
    return 0;
}

void worker(int index)
{
    pid_t pid = getpid();
    TLOG_INFO("Worker " << index << ": PID = " << pid << "");
    for (int i = 0; i < 5; ++i) {
        std::random_device rd;
        std::mt19937 gen(rd());
        std::uniform_int_distribution<int> dis(1, 10);
        int sleep_time = dis(gen);
        const auto store = ObjectStore::CreateObjectStore();
        auto initCode = store->Init(index + 3);
        auto k = std::to_string(index) + "_" + std::to_string(pid);
        auto putCode = store->PutFrom(k, k.data(), k.size());
        sleep(static_cast<unsigned int>(sleep_time));
        // sleep(5);
        if (initCode || putCode) {
            TLOG_ERROR("Worker " << index << " (PID " << pid << ") exiting after " << sleep_time << "s"
                                 << ", initCode=" << initCode << ", putCode=" << putCode);
            _exit(0);
        }
        store->TearDown();
    }
    TLOG_INFO("===========Worker exited,  " << index << ": PID = " << pid);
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
    if (strcmp(argv[1], "all") == 0) {
        int ret = 0;
        for (uint32_t i = 0; i < 3U; ++i) {
            sleep(5U);
            ret = TestAllCppInterface(StrU64(argv[2]), StrU64(argv[3]), StrU64(argv[4]));
        }
        return ret;
    }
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
        for (int i = list.size(); i > 0; --i) {
            auto it =
                std::find_if(list[i - 1].begin(), list[i - 1].end(), [](const char c) { return std::isdigit(c); });
            uint32_t tmp = std::stoul(std::string(1, *it));
            if (tmp > 0) {
                TLOG_INFO("change device id to " << tmp);
                g_deviceId = tmp;
                break;
            }
        }
        g_deviceId = std::strtoull(argv[1], nullptr, 10);
        g_store = ObjectStore::CreateObjectStore();
        if (!g_store) {
            TLOG_INFO("Error: Failed to create object store");
            return -1;
        }
        if (g_store->Init(g_deviceId) != 0) {
            TLOG_INFO("Error: Failed to initialize MMC Store");
            return -1;
        }
        StoreOperator operator_(BUFFER_SIZE);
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