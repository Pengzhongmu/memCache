//
// Created by l30026942 on 25-12-7.
//
// main.cpp
#include <iostream>
#include <string>
#include <thread>
#include <atomic>
#include <chrono>

#include "core/task_agent.h"
#include "core/mmc_task_imp.h"
#include "core/mmc_interface.h"
#include "utils/helper.h"
#include "utils/cuda_api.h"



void print_rank_info(const std::string& cur_rank,
                     const std::map<std::string, std::string>& rank_map) {
    std::cout << "Current rank: " << cur_rank << std::endl;
    std::cout << "All ranks:" << std::endl;
    for (const auto& [rank, addr] : rank_map) {
        std::cout << "  " << rank << " -> " << addr << std::endl;
    }
}

int parse_port(const std::map<std::string, std::string>& rank_map,
               const std::string& cur_rank) {
    auto it = rank_map.find(cur_rank);
    if (it == rank_map.end()) {
        std::cerr << "Error: Unknown rank '" << cur_rank << "'." << std::endl;
        return -1;
    }

    auto [ip, port] = parse_ip_port(it->second);
    if (port < 1024 || port > 65535) {
        std::cerr << "Error: Port must be between 1024 and 65535." << std::endl;
        return -1;
    }

    return port;
}

std::unique_ptr<TaskAgent> create_task_agent(std::string cur_rank, std::vector<std::string> task_commands,
                            const std::map<std::string, std::string>& rank_map,
                            int port) {
    auto handler = std::make_unique<MemcacheTaskHandler>();
    handler->setRankId(cur_rank); // 可按需调整
    auto agent = std::make_unique<TaskAgent>(std::move(handler), port);
    agent->Start();
    std::cout << "task agent started on port " << port << std::endl;

    return agent;
}

std::thread start_listener_thread(TaskAgent& agent) {
    std::atomic<bool> running{true};
    return std::thread([&agent, &running]() {
        std::cout << "Listener thread started, waiting for requests..." << std::endl;
        while (running.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (!running.load()) break;
        }
        std::cout << "Listener thread stopped." << std::endl;
    });
}

void run_command_loop(TaskAgent& agent,
                      std::vector<std::string>& task_commands,
                      const std::map<std::string, std::string>& rank_map,
                      std::thread& listener_thread) {
    std::cout << "Available commands: run/r, check/c, quit/q" << std::endl;

    std::atomic<bool> running{true};
    while (running.load()) {
        std::string command;
        std::cout << "> ";
        std::getline(std::cin, command);

        if (command == "quit" || command == "exit" || command == "q") {
            running.store(false);
            std::cout << "Shutting down..." << std::endl;
            break;
        }
        else if (command == "run" || command == "r") {
            task_commands = load_commands_from_file();
            if (!task_commands.empty()) {
                std::cout << "Successfully loaded " << task_commands.size() << " commands." << std::endl;
                for (size_t i = 0; i < task_commands.size(); ++i) {
                    std::cout << "[" << (i + 1) << "] " << task_commands[i] << std::endl;
                }
                agent.Execute(task_commands, rank_map);
            } else {
                std::cout << "Warning: No valid commands found after reload." << std::endl;
            }
        }
        else if (command == "check" || command == "c") {
            task_commands = load_commands_from_file();
            if (task_commands.empty()) {
                std::cout << "No tasks loaded." << std::endl;
            } else {
                for (size_t i = 0; i < task_commands.size(); ++i) {
                    std::cout << "[" << (i + 1) << "] " << task_commands[i] << std::endl;
                }
            }
            std::cout << "========================================\n" << std::endl;
        }
        else {
            std::cout << "Unknown command. Use:  run/r, check/c, quit/q" << std::endl;
        }
    }
}

void cleanup(TaskAgent& agent, std::thread& listener_thread) {
    agent.Stop();
    if (listener_thread.joinable()) {
        listener_thread.join();
    }
    std::cout << "Service stopped successfully." << std::endl;
}


int main(int argc, char* argv[]) {
    // 1. 初始化配置
    auto [cur_rank, rank_map] = parse_rank_config();
    print_rank_info(cur_rank, rank_map);

    // 2. 加载任务命令
    auto task_commands = load_commands_from_file();
    if (task_commands.empty()) {
        std::cerr << "Error: no tasks." << std::endl;
        return -1;
    }

    // 3. 解析端口
    int port = parse_port(rank_map, cur_rank);
    if (port == -1) return -1;

    // 4. 创建并启动任务代理
    auto agent = create_task_agent(cur_rank, std::move(task_commands), rank_map, port);

    // 5. 启动监听线程
    std::thread listener_thread = start_listener_thread(*agent);

    // 6. 触发客户端建链
    (void)GetGlobalMmcacheStore();

    // 7. 运行命令循环
    run_command_loop(*agent, task_commands, rank_map, listener_thread);

    // 8. 清理资源
    cleanup(*agent, listener_thread);

    return 0;
}
