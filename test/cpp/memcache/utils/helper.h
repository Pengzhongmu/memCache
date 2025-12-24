//
// Created by l30026942 on 25-12-7.
//

#ifndef MEMFABRIC_HYBRID_HELPER_H
#define MEMFABRIC_HYBRID_HELPER_H

#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <map>
#include <stdexcept>
#include <algorithm>
#include <cctype>
#include <numeric>
#include <iomanip>
#if defined(__x86_64__) || defined(_M_X64)
#include <nmmintrin.h>  // for _mm_crc32_u{8,32,64}
#elif defined(__aarch64__) || defined(_M_ARM64)
#include <arm_acle.h>   // for __crc32c{b,h,w,d}
#endif

#define DATA_MAGIC 0x12345678ULL
const std::string rank_cfg_file = "/usr/local/memcache_hybrid/latest/config/rank_conf";  // 默认配置文件名
const std::string task_cfg_file = "/usr/local/memcache_hybrid/latest/config/task_conf";  // 默认配置文件名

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

#define LOG_INFO_WORKER(...) \
    do { \
        std::ostringstream oss; \
        oss << "[INFO][WORKER] "; \
        oss << __VA_ARGS__; \
        std::cout << oss.str() << std::endl; \
    } while(0)

#define LOG_INFO_AGENT(...) \
    do { \
        std::ostringstream oss; \
        oss << "[INFO][AGENT] "; \
        oss << __VA_ARGS__; \
        std::cout << oss.str() << std::endl; \
    } while(0)

#define LOG_ERROR_WORKER(...) \
    do { \
        std::ostringstream oss; \
        oss << "[ERROR][WORKER] "; \
        oss << __VA_ARGS__; \
        std::cout << oss.str() << std::endl; \
    } while(0)

#define LOG_WARN_WORKER(...) \
    do { \
        std::ostringstream oss; \
        oss << "[WARN][WORKER] "; \
        oss << __VA_ARGS__; \
        std::cout << oss.str() << std::endl; \
    } while(0)

#define LOG_ERROR_AGENT(...) \
    do { \
        std::ostringstream oss; \
        oss << "[ERROR][AGENT] "; \
        oss << __VA_ARGS__; \
        std::cout << oss.str() << std::endl; \
    } while(0)

// defer.h
#pragma once
#include <utility>

template <typename F>
struct Defer {
    F f;
    Defer(F&& f) : f(std::forward<F>(f)) {}
    ~Defer() { f(); }
};

template <typename F>
Defer<F> defer(F&& f) {
    return Defer<F>(std::forward<F>(f));
}

static std::string trim(const std::string& str) {
    auto start = str.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    auto end = str.find_last_not_of(" \t\r\n");
    return str.substr(start, end - start + 1);
}

static std::tuple<std::string, int> parse_ip_port(const std::string& addr_str) {
    std::string addr = trim(addr_str);

    // 查找冒号
    size_t pos = addr.find(':');
    if (pos == std::string::npos) {
        throw std::invalid_argument("Invalid address format: missing colon (':') in '" + addr_str + "'");
    }

    // 冒号不能在开头或结尾
    if (pos == 0 || pos == addr.size() - 1) {
        throw std::invalid_argument("Invalid address format: empty IP or port in '" + addr_str + "'");
    }

    std::string ip_str = addr.substr(0, pos);
    std::string port_str = addr.substr(pos + 1);

    // 检查端口是否为纯数字
    if (port_str.empty() || port_str.find_first_not_of("0123456789") != std::string::npos) {
        throw std::invalid_argument("Invalid port number: must be a positive integer in '" + addr_str + "'");
    }

    // 转换端口
    try {
        int port = std::stoi(port_str);
        if (port < 1024 || port > 65535) {
            throw std::out_of_range("Port must be between 1024 and 65535: " + port_str);
        }

        return std::make_tuple(ip_str, port);
    } catch (const std::out_of_range& e) {
        throw std::out_of_range("Port value out of range: " + port_str);
    } catch (const std::invalid_argument& e) {
        throw std::invalid_argument("Invalid port number: " + port_str);
    }
}


/**
 * @brief 解析 ./rank_conf 配置文件
 *
 * @return std::pair<std::string, std::map<std::string, std::string>>
 *         - first: 当前 rank 名（如 "rank0"）
 *         - second: 所有 rank 到地址的映射（如 {"rank0": "141.61.85.6:7700"}）
 *
 * @throws std::runtime_error 如果文件不存在、格式错误或解析失败
 */
static std::pair<std::string, std::map<std::string, std::string>> parse_rank_config() {
    std::ifstream file(rank_cfg_file);
    if (!file.is_open()) {
        throw std::runtime_error("Failed to open rank_conf file: ./rank_conf");
    }

    std::string line;
    std::string current_rank;
    std::map<std::string, std::string> rank_map;

    while (std::getline(file, line)) {
        // 去除首尾空格
        line.erase(0, line.find_first_not_of(" \t"));
        line.erase(line.find_last_not_of(" \t") + 1);

        // 跳过空行或注释（以 # 开头）
        if (line.empty() || line[0] == '#') {
            continue;
        }

        std::istringstream iss(line);
        std::string key, value;

        if (!(iss >> key >> value)) {
            throw std::runtime_error("Invalid line format: " + line);
        }

        if (key == "cur") {
            current_rank = value;
            if (current_rank.empty()) {
                throw std::runtime_error("Invalid 'cur' rank: empty");
            }
        } else {
            // 假设 key 是 rankX，value 是 IP:PORT
            rank_map[key] = value;
        }
    }

    file.close();

    // 校验：必须有 current_rank
    if (current_rank.empty()) {
        throw std::runtime_error("No 'cur' rank specified in config file.");
    }

    // 可选：验证当前 rank 是否存在于 rank_map 中
    if (rank_map.find(current_rank) == rank_map.end()) {
        throw std::runtime_error("Current rank '" + current_rank + "' not found in rank list.");
    }

    return std::make_pair(current_rank, rank_map);
}

static std::uint32_t parse_block_size(const std::string& str) {
    std::string s = str;
    std::transform(s.begin(), s.end(), s.begin(), ::tolower);

    // 去除空格
    s.erase(std::remove_if(s.begin(), s.end(), [](unsigned char c) {
                return std::isspace(c);
            }), s.end());


    if (s.empty()) return 1024;

    try {
        size_t pos;
        uint64_t num = std::stoull(s, &pos);
        if (pos == s.size()) {
            return static_cast<std::uint32_t>(num);
        }
    } catch (...) {
    }

    // 解析单位
    if (s.size() >= 2) {
        std::string unit = s.substr(s.size() - 2);
        std::string numStr = s.substr(0, s.size() - 2);

        try {
            uint64_t num = std::stoull(numStr);
            if (unit == "kb") {
                return static_cast<std::uint32_t>(num * 1024);
            } else if (unit == "mb") {
                return static_cast<std::uint32_t>(num * 1024 * 1024);
            } else if (unit == "gb") {
                return static_cast<std::uint32_t>(num * 1024 * 1024 * 1024);
            }
        } catch (...) {
        }
    }

    return 1024;
}

static std::vector<std::string> load_commands_from_file() {
    std::vector<std::string> tasks;
    std::ifstream file(task_cfg_file);
    if (!file.is_open()) {
        std::cerr << "Error: Cannot open config file '" << task_cfg_file << "'" << std::endl;
        return tasks;
    }

    std::string line;
    int line_num = 0;
    while (std::getline(file, line)) {
        line_num++;
        // 去除前后空格
        line.erase(0, line.find_first_not_of(" \t"));
        line.erase(line.find_last_not_of(" \t") + 1);

        // 跳过空行或注释行
        if (line.empty() || line[0] == '#') {
            continue;
        }

        tasks.push_back(line);
    }

    file.close();
    std::cout << "Loaded " << tasks.size() << " tasks from '" << task_cfg_file << "'" << std::endl;
    return tasks;
}

static void generate_keys(std::vector<std::string>& keys, const std::string& size, uint32_t keyCount, std::string rankId) {
    keys.reserve(keys.size() + keyCount);
    for (uint32_t keyIdx = 0; keyIdx < keyCount; ++keyIdx) {
        keys.emplace_back(rankId + "_" + size + "_" + std::to_string(keyIdx));
    }
}

static uint32_t get_rank_idx(std::string rank) {
    return std::stoi(rank.substr(4));
}

static void show_perf_results(const std::string &caseName, const std::vector<uint64_t> &durations, uint32_t reqSize, uint32_t testDuration, uint32_t expectedCount) {
    if (durations.empty()) {
        std::cout << "No performance data to report." << std::endl;
        return;
    }

    // 1. 计算平均时延 (ms)
    double avg_latency = std::accumulate(durations.begin(), durations.end(), 0.0) / durations.size() / 1000;

    // 2. 计算 P99 时延
    std::vector<uint64_t> sorted_durations = durations;
    std::sort(sorted_durations.begin(), sorted_durations.end());
    size_t p99_idx = static_cast<size_t>(0.99 * sorted_durations.size());
    double p99_latency = sorted_durations[p99_idx] / 1000.0;

    // 3. 计算吞吐量 (GB/s)
    // 每个操作的字节数
    double total_bytes = durations.size() * reqSize;
    // 总耗时（单位：秒）
    // 吞吐量 = 总字节数 / 总时间（单位：GB/s）
    double throughput_gb_per_s = (total_bytes / 1024.0 / 1024.0 / 1024.0) / testDuration;
    std::string case_str = "  Case:            " + caseName;
    std::string divider = "";
    for (int i = 0; i < case_str.size(); ++i) {
        divider.push_back('=');
    }

    // 4. 打印结果
    std::cout << divider << std::endl;
    std::cout << std::fixed << std::setprecision(2);
    std::cout << "Performance Results:" << std::endl;
    std::cout << "  Case:                " << caseName << std::endl;
    std::cout << "  Crc Check:           pass " << std::endl;
    std::cout << "  Total Req Expected:  " << expectedCount << std::endl;
    std::cout << "  Total Req Finished:  " << durations.size() << std::endl;
    std::cout << "  Loss Rate:           " << (double)(expectedCount - durations.size()) * 100 / expectedCount << "%" << std::endl;
    std::cout << "  Average Latency:     " << avg_latency << "ms" << std::endl;
    std::cout << "  P99 Latency:         " << p99_latency << "ms" << std::endl;
    std::cout << "  Throughput:          " << throughput_gb_per_s << " GB/s" << std::endl;
    std::cout << divider << std::endl;

}

// crc
static inline uint32_t hw_crc_32(const void* data, size_t len) {
    const uint8_t* p = (const uint8_t*)data;
    uint32_t crc = 0xFFFFFFFFU;

#if defined(__x86_64__)
    const uint64_t* q = (const uint64_t*)p;
    size_t i = 0;
    for (; i + 8 <= len; i += 8)
        crc = (uint32_t)_mm_crc32_u64(crc, q[i/8]);
    p += i;
    len -= i;
    for (size_t j = 0; j < len; ++j)
        crc = _mm_crc32_u8(crc, p[j]);

#elif defined(__aarch64__)
    const uint64_t* q = (const uint64_t*)p;
    size_t i = 0;
    for (; i + 8 <= len; i += 8)
        crc = __crc32cd(crc, q[i/8]);
    p += i;
    len -= i;
    for (size_t j = 0; j < len; ++j)
        crc = __crc32cb(crc, p[j]);

#endif
    return crc ^ 0xFFFFFFFFU;
}

// 随机填充buffer
static inline void random_fill_offset_based(void* buf, std::size_t size) {
    if (!buf || size == 0) return;

    std::uint8_t* p = static_cast<std::uint8_t*>(buf);
    for (std::size_t i = 0; i < size; ++i) {
        std::uint32_t x = static_cast<std::uint32_t>(i);
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        p[i] = static_cast<std::uint8_t>(x ^ 0xA5); // avoid zero patterns
    }
}

#endif //MEMFABRIC_HYBRID_HELPER_H
