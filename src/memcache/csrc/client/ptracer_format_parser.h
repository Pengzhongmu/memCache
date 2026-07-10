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

#ifndef PTRACER_FORMAT_PARSER_H
#define PTRACER_FORMAT_PARSER_H

#include <cstdint>
#include <string>
#include <sstream>
#include <unordered_map>
#include <vector>
#include <cmath>

namespace ock {
namespace mmc {

// PtracerFormatParser: 解析 ptracer_get_all_tp_string() 输出
constexpr int K_PTRACER_TOKEN_COUNT = 12;        // ptracer 数据行最少列数

// ptracer 输出列索引
constexpr int K_PTRACER_COL_NAME = 2;            // tracepoint 名称
constexpr int K_PTRACER_COL_P50 = 7;             // P50 延时
constexpr int K_PTRACER_COL_P99 = 8;             // P99 延时
constexpr int K_PTRACER_COL_P999 = 9;            // P999 延时
constexpr int K_PTRACER_COL_AVG = 10;            // 平均延时
constexpr int K_PTRACER_COL_MAX = 11;            // 最大延时

class PtracerFormatParser {
public:
    struct TracepointValues {
        double p50{0.0};
        double p99{0.0};
        double p999{0.0};
        double avg{0.0};
        double max{0.0};
        bool valid{false};
    };

    explicit PtracerFormatParser(const char *ptracerText)
    {
        if (ptracerText != nullptr && ptracerText[0] != '\0') {
            Parse(ptracerText);
        }
    }

    // 按 tracepoint 名称查找解析后的值
    TracepointValues GetValues(const std::string &tpName) const
    {
        auto it = values_.find(tpName);
        if (it != values_.end()) {
            return it->second;
        }
        return TracepointValues{};
    }

    double GetP50(const std::string &tpName) const
    {
        return GetValues(tpName).p50;
    }
    double GetP99(const std::string &tpName) const
    {
        return GetValues(tpName).p99;
    }
    double GetP999(const std::string &tpName) const
    {
        return GetValues(tpName).p999;
    }
    double GetAvg(const std::string &tpName) const
    {
        return GetValues(tpName).avg;
    }
    double GetMax(const std::string &tpName) const
    {
        return GetValues(tpName).max;
    }

private:
    // 将一行文本按空格分割
    static std::vector<std::string> SplitLine(const std::string &line)
    {
        std::vector<std::string> tokens;
        std::istringstream iss(line);
        std::string token;
        while (iss >> token) {
            tokens.push_back(token);
        }
        return tokens;
    }

    // 安全将字符串转为 double，失败返回 0.0
    static double SafeStod(const std::string &s)
    {
        if (s.empty()) {
            return 0.0;
        }
        try {
            return std::stod(s);
        } catch (...) {
            return 0.0;
        }
    }

    void Parse(const char *text)
    {
        std::istringstream stream(text);
        std::string line;
        bool firstLine = true;

        while (std::getline(stream, line)) {
            if (line.empty()) {
                continue;
            }

            if (firstLine) {
                firstLine = false;
                // 跳过 header 行 (以 "NAME" 标识)
                auto headerTokens = SplitLine(line);
                if (headerTokens.size() > 1 &&
                    headerTokens[1] == "NAME") {
                    continue;
                }
            }

            auto tokens = SplitLine(line);
            if (tokens.size() < K_PTRACER_TOKEN_COUNT) {
                continue;
            }

            TracepointValues vals;
            vals.p50 = SafeStod(tokens[K_PTRACER_COL_P50]);
            vals.p99 = SafeStod(tokens[K_PTRACER_COL_P99]);
            vals.p999 = SafeStod(tokens[K_PTRACER_COL_P999]);
            vals.avg = SafeStod(tokens[K_PTRACER_COL_AVG]);
            vals.max = SafeStod(tokens[K_PTRACER_COL_MAX]);
            vals.valid = true;

            const std::string &name = tokens[K_PTRACER_COL_NAME];
            values_[name] = vals;
        }
    }

    std::unordered_map<std::string, TracepointValues> values_;
};

} // namespace mmc
} // namespace ock

#endif // PTRACER_FORMAT_PARSER_H
