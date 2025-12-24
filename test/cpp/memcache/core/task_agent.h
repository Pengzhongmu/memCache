//
// Created by l30026942 on 25-12-7.
//

#ifndef MEMFABRIC_HYBRID_TASK_PROXY_H
#define MEMFABRIC_HYBRID_TASK_PROXY_H
#pragma once
#include "task.h"
#include "../3rd/httplib.h"
#include <vector>
#include <string>
#include <memory>
#include <thread>

class TaskAgent{
public:

    TaskAgent(std::unique_ptr<ITaskHandler> handler, int httpPort = 8080)
        : handler_(std::move(handler)), port_(httpPort) {}

    void Start();

    void Stop();

    void Execute(const std::vector<std::string>& commands, const std::map<std::string, std::string>& rank_map);

    bool SendTask(std::string& rank, std::string& rankAddr, Task& task, std::vector<uint64_t> &durations, std::vector<uint32_t> &ranksCrc, char &crcRes);

private:
    std::unique_ptr<ITaskHandler> handler_;
    int port_;
    std::unique_ptr<std::thread> server_thread_;
    std::atomic<bool> running_{false};
    std::mutex mtx_;

    void execute_cmds(const std::vector<std::string>& cmd_commands,
                      const std::map<std::string, std::string>& rank_map);
};

#endif //MEMFABRIC_HYBRID_TASK_PROXY_H
