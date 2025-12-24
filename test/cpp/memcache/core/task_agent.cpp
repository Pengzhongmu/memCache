//
// Created by l30026942 on 25-12-7.
//

// task_agent.cpp
#include <iostream>
#include "../utils/helper.h"
#include "../3rd/json.h"
#include "mmc_task_imp.h"
#include "task_agent.h"

// 启动服务，监听任务
void TaskAgent::Start() {
    // start mmc client
#ifdef USE_CUDA
    LOG_INFO_AGENT("current local buffer type: cuda");
#endif

    LOG_INFO_AGENT("start mmc client...");
    // start agent
    LOG_INFO_AGENT("start agent...");
    running_ = true;
    server_thread_ = std::make_unique<std::thread>([this]() {
        httplib::Server svr;

        svr.Post("/task", [this](const httplib::Request& req, httplib::Response& res) {
            try {
                auto result = handler_->handleTask(req.body);
                res.set_content(result.dump(), "application/json");
            } catch (const std::exception& e) {
                res.status = 400;
                res.set_content(e.what(), "text/plain");
            }
        });

        LOG_INFO_AGENT("Worker listening on port " << port_);
        svr.listen("0.0.0.0", port_);
    });
}

void TaskAgent::Stop() {
    if (running_) {
        running_ = false;
        if (server_thread_ && server_thread_->joinable()) {
            server_thread_->join();
        }
    }
}

bool TaskAgent::SendTask(std::string& rank, std::string& rankAddr, Task& task_, std::vector<uint64_t> &durations, std::vector<uint32_t> &ranksCrc, char &crcRes) {
    try {
        MemcacheTask &task = reinterpret_cast<MemcacheTask &>(task_);
        uint32_t *rankCrc = nullptr;
        if (task.opType == 0) {
            for (size_t i = 0; i < task.ranks.size(); i++)
            {
                auto rankIdx = get_rank_idx(task.ranks[i]);
                task.ranksCrc.push_back(ranksCrc[rankIdx]);
            }
        } else {
            auto rankIdx = get_rank_idx(rank);
            rankCrc = &(ranksCrc[rankIdx]);
        }
        httplib::Client cli(rankAddr);
        auto payload = task.Serialize();
        auto res = cli.Post("/task", payload, "application/json");
        if (res && res->status == 200) {
            LOG_INFO_AGENT("[COM] Task sent successfully to " << rankAddr << ", payload:" << std::endl << payload);
            try {
                json response_json = json::parse(res->body);
                // 检查状态
                if (response_json["status"] == "success") {
                    try {
                        auto response = json::parse(res->body);

                        if (task.opType == 0) {
                            if (!response.contains("durations") || !response["durations"].is_array()) {
                                throw std::runtime_error("'durations' field missing or not an array in reponse of get request");
                            } else {
                                for (const auto& item : response["durations"]) {
                                    std::lock_guard<std::mutex> lock(mtx_);
                                    durations.push_back(item.get<uint64_t>());
                                }
                            }

                            if (!response.contains("crcRes")) {
                                throw std::runtime_error("crc filed is missing in reponse of get request");
                            } else {  
                               crcRes = response["crcRes"].get<bool>();
                            }
                        } else
                        {
                            if (!response.contains("crc")) {
                                throw std::runtime_error("crc filed is missing in reponse of put request");
                            } else {
                                *rankCrc = response["crc"].get<uint32_t>();
                            }
                        }
                    } catch (const json::parse_error& e) {
                        LOG_ERROR_AGENT("JSON parse error: " << e.what());
                    } catch (const json::type_error& e) {
                        LOG_ERROR_AGENT("JSON type error (e.g., wrong type in 'durations'): " << e.what());
                    } catch (const std::exception& e) {
                        LOG_ERROR_AGENT("Unexpected error: " << e.what());
                    }
                } else {
                    LOG_ERROR_AGENT("Server returned error: " << response_json["message"]);
                }
            } catch (const json::parse_error& e) {
                LOG_ERROR_AGENT("JSON parse error: " << e.what());
            }
            return true;
        } else {
            LOG_ERROR_AGENT("[COM] Failed to send task to " << rankAddr
                      << ": " << (res ? std::to_string(res->status) : "no response"));
            return false;
        }
    } catch (std::exception& e) {
        LOG_ERROR_AGENT("Exception sending task: " << e.what());
        return false;
    }
}

std::unique_ptr<TaskCmd> parse_task_cmd(std::map<std::string, std::string> &params)
{
    auto task = std::make_unique<MemcacheTask>();
    auto ret = task->FillFrom((void *)(&params));
    if (!ret) {
        return nullptr;
    }

    // 必须参数：srcRanks
    if (params.find("srcRanks") == params.end()) {
        throw std::invalid_argument("Error: srcRanks is required to dispatch tasks");
    }

    // 解析 srcRanks
    std::string srcStr = params.at("srcRanks");
    std::istringstream srcIss(srcStr);
    std::string rank;
    std::vector<std::string> srcRanks;
    while (std::getline(srcIss, rank, ',')) {
        if (!rank.empty()) {
            srcRanks.push_back("rank" + rank);
        }
    }

    // 创建动态对象并返回 unique_ptr
    auto cmd = std::make_unique<TaskCmd>();
    cmd->srcRanks = std::move(srcRanks);
    cmd->task = std::move(task);

    return cmd; // 成功返回 unique_ptr
}

std::vector<TaskCmd> parse_memcache_config(const std::vector<std::string> &cmds)
{
    std::vector<TaskCmd> tasks;

    for (const std::string &line : cmds) {
        std::map<std::string, std::string> params;
        std::istringstream lineIss(line);
        std::string token;

        while (std::getline(lineIss, token, ' ')) {
            size_t eq = token.find('=');
            if (eq != std::string::npos) {
                std::string key = token.substr(0, eq);
                std::string value = token.substr(eq + 1);
                params[key] = value;
            }
        }
        auto task = parse_task_cmd(params);
        if (!task) {
            continue;
        }
        tasks.push_back(std::move(*task));
    }

    return tasks;
}

void TaskAgent::execute_cmds(const std::vector<std::string> &cmd_commands, const std::map<std::string, std::string> &rank_map)
{
    auto cmds = parse_memcache_config(cmd_commands);
    std::vector<uint64_t> durations;
    std::vector<uint32_t> ranksCrc(256, 0);
    std::vector<char> crcRes(256, 1);
    uint32_t cmd_idx = 0;
    uint32_t e2e_cnt = 0;
    
    for (TaskCmd &cmd : cmds) {
        std::vector<std::thread> threads;
        bool sendFailed = false;
        for (size_t i = 0; i < cmd.srcRanks.size(); i++)
        {
            auto &rank = cmd.srcRanks[i];
            threads.emplace_back([&,i]() {
                auto it = rank_map.find(rank);
                if (it != rank_map.end()) {
                    // 使用该地址
                    std::string url = "http://" + it->second;
                    this->SendTask(rank, url, *(cmd.task), durations, ranksCrc, crcRes[i]);
                } else {
                    LOG_ERROR_AGENT("Rank addr not found: " << rank << ", send request failed, cmd idx:" << cmd_idx);
                    sendFailed = true;
                }
            });
        }

        for (auto &t : threads) {
            if (t.joinable()) {
                t.join();
            }
        }

        if (sendFailed) {
            return;
        }

        for (size_t i = 0; i < cmd.srcRanks.size(); i++){
            if (!crcRes[i]) {
                LOG_ERROR_AGENT("crc verify failed, cmd idx:" << cmd_idx  <<" srcRank:"<< cmd.srcRanks[i]);
                return;
            }
        }

        // 写为预埋数据，不打印性能信息
        if (((MemcacheTask *)cmd.task.get())->opType == 1) {
            cmd_idx++;
            continue;
        }
        auto ioSize = parse_block_size(((MemcacheTask *)cmd.task.get())->blockSize) * ((MemcacheTask *)cmd.task.get())->keyCount;
        auto reqPathCount = cmd.srcRanks.size() * ((MemcacheTask *)cmd.task.get())->ranks.size();
        auto expectedReqCount = reqPathCount * ((MemcacheTask *)cmd.task.get())->duration * ((MemcacheTask *)cmd.task.get())->qps * ((MemcacheTask *)cmd.task.get())->threads;
        show_perf_results(cmd_commands[cmd_idx++], durations, ioSize, ((MemcacheTask *)cmd.task.get())->duration, expectedReqCount);
    }
}

void TaskAgent::Execute(const std::vector<std::string>& commands, const std::map<std::string, std::string>& rank_map)
{
    execute_cmds(commands, rank_map);
}

