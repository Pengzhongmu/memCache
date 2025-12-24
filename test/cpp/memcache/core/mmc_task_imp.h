#ifndef MEMFABRIC_HYBRID_MEMCACHE_TASK_H
#define MEMFABRIC_HYBRID_MEMCACHE_TASK_H

#include <iostream>
#include <vector>
#include <string>
#include <sstream>
#include <stdexcept>
#include <mutex>
#include "../3rd/json.h"
#include "../utils/helper.h"
#include "task.h"
#include "gen_perf.h"
#include "mmcache_store.h"
#include "../utils/cuda_api.h"

using json = nlohmann::json;

class MemcacheTask : public Task {
public:
    std::string   rankId = "";
    std::uint32_t opType = 0;          // 0: read, 1: put
    std::uint32_t threads = 1;
    std::uint32_t keyCount = 1;        // 非重复的 key 数量
    std::uint32_t dummyKeyCount = 0; // 重复的 key 数量
    std::string blockSize = "1KB";       // batchPut 的 value 大小
    std::uint32_t qps = 1;      // 每秒下发数
    std::uint32_t duration = 1;  // 单位为s
    std::vector<std::string> ranks;
    std::vector<uint32_t> ranksCrc; // 每个rank本地预埋数据的buffer crc (每个key采用相同的buffer)

    json serialize() {
        json j;
        j["opType"] = opType;
        j["threads"] = threads;
        j["keyCount"] = keyCount;
        j["dummyKeyCount"] = dummyKeyCount;
        j["blockSize"] = blockSize;
        j["qps"] = qps;
        j["duration"] = duration;
        j["ranks"] = ranks;
        j["ranksCrc"] = ranksCrc;
        return j;
    }

    MemcacheTask(){};

    MemcacheTask(std::string payload){
        json j = json::parse(payload);
        // 2. 反序列化 MemcacheTask
        opType = j.value("opType", 0);
        threads = j.value("threads", 1);
        keyCount = j.value("keyCount", 0);
        dummyKeyCount = j.value("dummyKeyCount", 0);
        blockSize = j.value("blockSize", "1KB");
        qps = j.value("qps", 1);
        duration = j.value("duration", 1);
        ranks = j.value("ranks", std::vector<std::string>{});
        ranksCrc = j.value("ranksCrc", std::vector<uint32_t>{});
    };

    std::string Serialize() override {
        return serialize().dump();
    }

    bool FillFrom(void *anyType) override {
        if (!anyType) {
            return false; // 安全检查
        }

        // 将 void* 转回 std::map<std::string, std::string>*
        auto* params = static_cast<std::map<std::string, std::string>*>(anyType);
        return FillFromMap(*params);
    }

private:
    bool FillWriteFromMap(const std::map<std::string, std::string>& params) {
        if (params.find("keyCount") != params.end()) {
            this->keyCount = static_cast<uint32_t>(std::stoi(params.at("keyCount")));
        } else {
            LOG_ERROR_AGENT("keyCount is required for write task.");
            return false;
        }

        if (params.find("blockSize") != params.end()) {
            this->blockSize = params.at("blockSize");
        } else {
            LOG_ERROR_AGENT("blockSize is required for write task.");
            return false;
        }

        if (params.find("dummyKeyCount") != params.end()) {
            this->dummyKeyCount = static_cast<uint32_t>(std::stoi(params.at("dummyKeyCount")));
        }
        this->opType = 1;
        return true;
    }

    bool FillReadFromMap(const std::map<std::string, std::string>& params) {
        // 读任务必须参数（threads, qps, duration）
        if (params.find("threads") == params.end()) {
            LOG_ERROR_AGENT("Error: threads is required for read task.");
            return false;
        }
        uint32_t threads = static_cast<uint32_t>(std::stoi(params.at("threads")));

        if (params.find("keyCount") == params.end()) {
            LOG_ERROR_AGENT("Error: keyCount is required for read task.");
            return false;
        }
        uint32_t keyCount = static_cast<uint32_t>(std::stoi(params.at("keyCount")));

        if (params.find("blockSize") == params.end()) {
            LOG_ERROR_AGENT("Error: blockSize is required for read task.");
            return false;
        }
        std::string blockSize = params.at("blockSize");

        if (params.find("qps") == params.end()) {
            LOG_ERROR_AGENT("Error: qps is required for read task.");
            return false;
        }
        uint32_t qps = static_cast<uint32_t>(std::stoi(params.at("qps")));

        if (params.find("duration") == params.end()) {
            LOG_ERROR_AGENT("Error: duration is required for read task.");
            return false;
        }
        uint32_t duration = static_cast<uint32_t>(std::stoi(params.at("duration")));

        // dummyKeyCount（可选）
        uint32_t dummyKeyCount = 0;
        if (params.find("dummyKeyCount") != params.end()) {
            dummyKeyCount = static_cast<uint32_t>(std::stoi(params.at("dummyKeyCount")));
        }

        if (params.find("dstRanks") == params.end()) {
            LOG_ERROR_AGENT("Error: dstRanks is required for opType=1 (read task)");
            return false;
        }

        // 解析 dstRanks
        std::string dstStr = params.at("dstRanks");
        std::istringstream dstIss(dstStr);
        std::string rank;
        while (std::getline(dstIss, rank, ',')) {
            if (!rank.empty()) {
                this->ranks.push_back("rank" + rank);
            }
        }

        this->opType = 0; // read
        this->threads = threads;
        this->keyCount = keyCount;
        this->dummyKeyCount = dummyKeyCount;
        this->blockSize = blockSize;
        this->qps = qps;
        this->duration = duration;

        return true;
    }

    bool FillFromMap(const std::map<std::string, std::string>& params) {
        if (params.find("opType") == params.end()) {
            LOG_ERROR_AGENT("Error: opType is required");
            return false;
        }
        uint32_t opType = static_cast<uint32_t>(std::stoi(params.at("opType")));

        if (opType == 0) {
            return FillReadFromMap(params);
        } else if (opType == 1) {
            return FillWriteFromMap(params);
        } else {
            LOG_ERROR_AGENT("unsupported optype: " << opType <<", should be 1:write 0:read");
            return false;
        }
    }
};

// ===================== MemcacheTaskHandler =====================
class MemcacheTaskHandler : public ITaskHandler {
private:
    std::string rankId_ = "";
    std::atomic<bool> busy_{false}; // 单次只处理一个任务，需要验大压力请调大任务参数
    std::uint32_t curCrc_;
    void *presetBuffer_;
    bool useCuda_ = false;

    MmcacheStore* GetMmcStore() {
        static MmcacheStore* instance = nullptr;
        static std::once_flag flag;

        std::call_once(flag, []() {
            instance = new MmcacheStore();
            if (!instance) {
                throw std::runtime_error("Failed to create global MmcacheStore instance.");
            }

            int ret = instance->Init(0);
            if (ret != 0) {
                delete instance;
                instance = nullptr;
                throw std::runtime_error("Failed to initialize global MmcacheStore.");
            }
        });

        return instance;
    }

    // 模拟 get 操作（多线程）
    int get(std::vector<std::string> &ranks, std::uint32_t keyCount, std::uint32_t dummyKeyCount,
            std::string blockSize,
            std::uint32_t qps, // 每秒下发数
            std::uint32_t duration,
            std::uint32_t threads,
            std::vector<uint64_t> &durations_us,
            std::vector<uint32_t> ranksCrc32,
            bool &crcVerifyResult)
    {
        std::string rank_list = "[";
        for (size_t i = 0; i < ranks.size(); ++i) {
            if (i > 0) rank_list += ", ";
            rank_list += "\"" + ranks[i] + "\"";
        }
        rank_list += "]";

        LOG_INFO_WORKER("kv get start, ranks: " << rank_list
                                         << ", keyCount: " << keyCount
                                         << ", dummyKeyCount: " << dummyKeyCount
                                         << ", blockSize: " << blockSize
                                         << ", qps: " << qps
                                         << ", duration: " << duration
                                         << ", threads: " << threads);

        auto store = GetMmcStore();
        auto ret = perf(store, blockSize, keyCount, dummyKeyCount, threads, ranks, qps, duration, durations_us, ranksCrc32, crcVerifyResult, useCuda_);
        LOG_INFO_WORKER("kv get finished ret:" << ret);
        return ret;
    }

    // 模拟 put 操作（单线程）
    int put(std::string &rankId, std::uint32_t keyCount, std::uint32_t dummyKeyCount, std::string &blockSize, uint32_t &crc32)
    {
        LOG_INFO_WORKER("kv put local start, keyCount:" << keyCount
                                                << ", dummyKeyCount:" << dummyKeyCount
                                                << ", blockSize:" << blockSize);
        uint64_t sz = parse_block_size(blockSize);
        if (sz == 0) {
            LOG_ERROR_WORKER("Invalid size string: " << blockSize);
            return -1;
        }
        void *patterBuffer = malloc(sz);
        random_fill_offset_based(patterBuffer, sz);
        crc32 = hw_crc_32(patterBuffer, sz);
        LOG_INFO_AGENT("crc gen success:" << crc32);
        auto store = GetMmcStore();
        auto ret = gen(store, rankId, keyCount, dummyKeyCount, blockSize, patterBuffer, useCuda_);
        return ret;
    }

public:
    void setRankId(std::string rank)
    {
        rankId_ = rank;
        GetMmcStore(); // 提前激活建链
    }

    bool setUseCuda(bool useCuda)
    {
        useCuda_ = useCuda;
        if (useCuda_) {
            char *path = std::getenv("CUDA_HOME");
            BM_VALIDATE_RETURN(path != nullptr, "Environment CUDA_HOME is not set.", BM_ERROR);
            auto libPath = std::string(path).append("/lib64");
            return CudaApi::LoadLibrary(libPath);
        }
        return true;
    }

    nlohmann::json handleTask(const std::string &payload) override
    {
        if (busy_.exchange(true, std::memory_order_acquire)) {
            return json{{"status", "error"}, {"message", rankId_ + " is busy"}};
        }

        auto d = defer([this]() {
            busy_.store(false, std::memory_order_release);
        });

        try {
            LOG_INFO_WORKER("[COM] recv payload:" << payload);
            MemcacheTask memcacheTask(payload);
            if (memcacheTask.opType == 0 && memcacheTask.ranks.empty()) {
                return json{{"status", "error"}, {"message", "empty ranks in read request is not allowed"}};
            }
            std::vector<uint64_t> durations;
            int result = 0;
            uint32_t crc = 0;
            bool crcRes = true;
            if (memcacheTask.opType == 0) {
                result = get(memcacheTask.ranks, memcacheTask.keyCount, memcacheTask.dummyKeyCount,
                             memcacheTask.blockSize, memcacheTask.qps, memcacheTask.duration,
                             memcacheTask.threads, durations, memcacheTask.ranksCrc, crcRes);
            } else if (memcacheTask.opType == 1) {
                result = put(rankId_, memcacheTask.keyCount, memcacheTask.dummyKeyCount, memcacheTask.blockSize, crc);
            } else {
                std::cerr << "Invalid opType: " << memcacheTask.opType << std::endl;
                return json{{"status", "error"}, {"message", "Invalid opType"}};
            }

            if (result == 0) {
                json response;
                response["status"] = "success";
                response["message"] = "Task processed";
                response["durations"] = durations;
                response["crcRes"] = crcRes;
                response["crc"] = crc;
                return response;
            } else {
                json response;
                response["status"] = "error";
                response["message"] = "Operation failed";
                return response;
            }

        } catch (json::parse_error &e) {
            std::cerr << "JSON parse error: " << e.what() << std::endl;
            return json{{"status", "error"}, {"message", "Invalid JSON payload"}};
        } catch (std::exception &e) {
            std::cerr << "Exception: " << e.what() << std::endl;
            return json{{"status", "error"}, {"message", "Internal Error"}};
        }
    }
};

#endif