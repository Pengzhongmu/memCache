//
// Created by l30026942 on 25-12-7.
//

// task_agent.cpp
#include <iostream>
#include "../utils/helper.h"
#include "../3rd/json.h"
#include "mmc_task_imp.h"
#include "cmd_executor.h"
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

bool TaskAgent::SendTask(std::string& rankAddr, Task& task, std::vector<uint64_t> &durations) {
    try {
        httplib::Client cli(rankAddr);
        auto payload = task.Serialize();
        auto res = cli.Post("/task", task.Serialize(), "application/json");
        if (res && res->status == 200) {
            LOG_INFO_AGENT("[COM] Task sent successfully to " << rankAddr << ", payload:" << std::endl << payload);
            try {
                json response_json = json::parse(res->body);
                // 检查状态
                if (response_json["status"] == "success") {
                    try {
                        auto response = json::parse(res->body);

                        if (!response.contains("durations") || !response["durations"].is_array()) {
                            throw std::runtime_error("'durations' field missing or not an array");
                        }

                        for (const auto& item : response["durations"]) {
                            std::lock_guard<std::mutex> lock(mtx_);
                            durations.push_back(item.get<uint64_t>());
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
        return nullptr; // 失败时返回空指针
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
    uint32_t cmd_idx = 0;
    for (TaskCmd &cmd : cmds) {
        std::vector<std::thread> threads;
        // 为每个 rank 启动一个独立线程
        for (std::string &rank : cmd.srcRanks) {
            threads.emplace_back([&]() {
                auto it = rank_map.find(rank);
                if (it != rank_map.end()) {
                    auto addr = it->second; // 获取 value
                    std::string url = "http://" + addr;
                    this->SendTask(url, *(cmd.task), durations);
                } else {
                    // rank 不存在
                    LOG_ERROR_AGENT("Rank addr not found: " << rank);
                }
            });
        }
        for (auto &t : threads) {
            if (t.joinable()) {
                t.join();
            }
        }
        LOG_INFO_AGENT("!!!!!!!!!!!!!!!!! task finished");
        auto ioSize = parseBlockSize(((MemcacheTask *)cmd.task.get())->blockSize) * ((MemcacheTask *)cmd.task.get())->keyCount;
        printPerfResult(cmd_commands[cmd_idx++], durations, ioSize);
    }
}

void TaskAgent::Execute(const std::vector<std::string>& commands, const std::map<std::string, std::string>& rank_map)
{
    execute_cmds(commands, rank_map);
}

