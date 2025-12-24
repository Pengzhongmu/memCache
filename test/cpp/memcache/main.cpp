//
// Created by l30026942 on 25-12-7.
//
// main.cpp
#include <iostream>
#include <string>
#include <thread>
#include <atomic>
#include <chrono>
#include <getopt.h>

#include "core/task_agent.h"
#include "core/mmc_task_imp.h"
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
                            int port, bool use_cuda) {
    auto handler = std::make_unique<MemcacheTaskHandler>();
    handler->setRankId(cur_rank); // 可按需调整
    auto ret = handler->setUseCuda(use_cuda); // 可按需调整
    if (!ret) {
        return nullptr;
    }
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

int parse_args(int argc, char* argv[], bool *use_cuda) {
    int opt;
    const struct option long_options[] = {
        {"help", no_argument, nullptr, 'h'},
        {"cuda", required_argument, nullptr, 'c'},
        {nullptr, 0, nullptr, 0}
    };

    while ((opt = getopt_long(argc, argv, "hc:", long_options, nullptr)) != -1) {
        switch (opt) {
            case 'h':
                std::cout << "Usage: " << argv[0] << " [--cuda=on|off]" << std::endl;
                std::cout << "Options:" << std::endl;
                std::cout << "  --cuda=on    Enable CUDA acceleration (default: off)" << std::endl;
                std::cout << "  --cuda=off   Disable CUDA (default)" << std::endl;
                return 0;
            case 'c': {
                if (!optarg) { // 防御性检查
                    std::cerr << "Error: --cuda requires an argument." << std::endl;
                    return -1;
                }
                std::string cuda_arg = optarg;
                if (cuda_arg == "on" || cuda_arg == "ON" || cuda_arg == "1") {
                    *use_cuda = true;
                } else if (cuda_arg == "off" || cuda_arg == "OFF" || cuda_arg == "0") {
                    *use_cuda = false;
                } else {
                    std::cerr << "Error: --cuda must be 'on' or 'off'." << std::endl;
                    return -1;
                }
                break;
            }
            case '?':
            default:
                std::cerr << "Error: Unknown option." << std::endl;
                std::cout << "Usage: " << argv[0] << " [--cuda=on|off]" << std::endl;
                return -1;
        }
    }
    return 0;
}

int main(int argc, char* argv[]) {
    bool use_cuda = false;
    // 0.读取参数
    auto ret = parse_args(argc, argv, &use_cuda);
    if (ret != 0) {
        return -1;
    }
    auto [cur_rank, rank_map] = parse_rank_config();
    print_rank_info(cur_rank, rank_map);

    auto task_commands = load_commands_from_file();
    if (task_commands.empty()) {
        std::cerr << "Error: no tasks." << std::endl;
        return -1;
    }

    int port = parse_port(rank_map, cur_rank);
    if (port == -1) return -1;

    auto agent = create_task_agent(cur_rank, std::move(task_commands), rank_map, port, use_cuda);

    std::thread listener_thread = start_listener_thread(*agent);

    run_command_loop(*agent, task_commands, rank_map, listener_thread);

    cleanup(*agent, listener_thread);

    return 0;
}
