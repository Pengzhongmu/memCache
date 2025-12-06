#include "mmc_benchmark_common.h"

using namespace  ock::mmc;

#define LOG_INFO(...) \
    do { \
        std::ostringstream oss; \
        oss << "[INFO] "; \
        oss << __VA_ARGS__; \
        std::cout << oss.str() << std::endl; \
    } while(0)

#define LOG_ERROR(...) \
    do { \
        std::ostringstream oss; \
        oss << "[ERROR] "; \
        oss << __VA_ARGS__; \
        std::cerr << oss.str() << std::endl; \
    } while(0)

void gen(
    MmcacheStore* store,
    const std::string& size,
    uint32_t keys_per_thread,
    uint32_t num_threads
) {
    LOG_INFO("put: size=" << size
          << ", keys_per_thread=" << keys_per_thread
          << ", num_threads=" << num_threads);

    std::vector<std::vector<std::string>> all_keys(num_threads);
    std::vector<std::vector<void*>> all_buffers(num_threads);
    std::vector<std::vector<size_t>> all_sizes(num_threads);
    uint64_t sz = stringSizeToBytes(size);
    if (sz == 0) {
        return;
    }

    for (uint32_t threadIdx = 0; threadIdx < num_threads; ++threadIdx) {
        auto& keys = all_keys[threadIdx];
        auto& buffers = all_buffers[threadIdx];
        auto& sizes = all_sizes[threadIdx];

        keys.reserve(keys_per_thread);
        buffers.reserve(keys_per_thread);
        sizes.reserve(keys_per_thread);

        for (uint32_t keyIdx = 0; keyIdx < keys_per_thread; ++keyIdx) {
            std::string key = size + "_" + std::to_string(threadIdx) + "_" + std::to_string(keyIdx);
            keys.push_back(key);

            void* buffer = malloc(sz);
            if (!buffer) {
                LOG_ERROR("Thread " << threadIdx << ": malloc failed for key " << key);

                continue;
            }
            buffers.push_back(buffer);
            sizes.push_back(sz);

            uint8_t* data = static_cast<uint8_t*>(buffer);
            std::memset(data, 'A' + (threadIdx % 26), sz);
        }
    }
    
    std::vector<std::thread> threads;
    std::atomic<size_t> success_count{0};
    std::atomic<size_t> fail_count{0};
    
    for (uint32_t threadIdx = 0; threadIdx < num_threads; ++threadIdx) {
        threads.emplace_back([&, threadIdx]() {
            auto& keys = all_keys[threadIdx];
            auto& buffers = all_buffers[threadIdx];
            auto& sizes = all_sizes[threadIdx];

            auto start = std::chrono::high_resolution_clock::now();

            ReplicateConfig replicateConfig = {};
            LOG_INFO("######################store->BatchPutFrom: keys count = " << keys.size()
                    << ", buffer count = " << buffers.size()
                    << "######################");
            std::vector<int> result = store->BatchPutFrom(
                keys, buffers, sizes, 3, replicateConfig
            );
            
            auto end = std::chrono::high_resolution_clock::now();
            auto duration = std::chrono::duration_cast<std::chrono::microseconds>(end - start);

            for (int res : result) {
                if (res == 0) success_count.fetch_add(1);
                else fail_count.fetch_add(1);
            }

            LOG_INFO("Thread " << threadIdx << ": " << keys.size() << " keys written in " 
            << duration.count() << " us, Success=" << success_count.load()
            << ", Fail=" << fail_count.load());

            for (void* b : buffers) {
                free(b);
            }
        });
    }

    for (auto& t : threads) {
        if (t.joinable()) t.join();
    }

    size_t total = success_count.load() + fail_count.load();
    LOG_INFO("gen completed: Total=" << total
          << ", Success=" << success_count.load()
          << ", Fail=" << fail_count.load());
}

// ================== 主函数: 仅生成数据 ==================
// int main(int argc, char* argv[]) {
//     if (argc < 4) {
//         std::cerr << "Usage: " << argv[0]
//                     << "<opType> <size> <keys_per_thread> <num_threads>"
//                     << std::endl;
//         std::cerr << "Example: " << argv[0]
//                     << " 'data' 1000 10 keys.txt" << std::endl;
//         return -1;
//     }

//     std::string size = argv[1];
//     uint32_t keys_per_thread = std::stoul(argv[2]);
//     uint32_t num_threads = std::stoul(argv[3]);
//     // std::string output_key_file = argv[4];

//     store = new MmcacheStore();
//     if (!store) {
//         LOG_ERROR("Failed to create MmcacheStore instance.");
//         return 0;
//     }

//     int ret = store->Init(7); // 默认使用设备0
//     if (ret != 0) {
//         LOG_ERROR("Failed to initialize MMCacheStore.");
//         // delete store;
//         return 0;
//     }

//     prepopulateOnly(size, keys_per_thread, num_threads);
//     while (true)
//     {
//         LOG_INFO("sleep 2s...");
//         std::this_thread::sleep_for(std::chrono::duration<double>(2));
//     }

//     return 0;
// }
