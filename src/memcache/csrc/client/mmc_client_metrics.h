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

#ifndef MMC_CLIENT_METRICS_H
#define MMC_CLIENT_METRICS_H

#include <cstdint>
#include <string>
#include <sstream>
#include <unordered_map>
#include <vector>
#include <cmath>

namespace ock {
namespace mmc {

// ============================================================================
// PtracerFormatParser: 解析 ptracer_get_all_tp_string() 输出
// ============================================================================
// ptracer FormatString 格式 (空格分隔，实际 12 列，因 TIME 字段含日期和时间两部分):
//   DATE       TIME      NAME   BEGIN  GOOD_END  BAD_END  ON_FLY  P50(us)  P99(us)  P999(us)  AVG(us)  MAX(us)
// 列索引:       0         1       2       3        4        5        6       7         8        9        10       11
//
// 注意: CurrentTimeString() 输出 "YYYY-MM-DD HH:MM:SS    " (含空格),
//       按空格分割后 DATE 和 TIME 分别占据 token[0] 和 token[1]。
//
// 使用方式:
//   PtracerFormatParser parser(ptracer_get_all_tp_string());
//   double p50 = parser.GetP50("TP_MMC_LOCAL_BATCH_PUT_SYNC");
//   double p99 = parser.GetP99("TP_MMC_LOCAL_BATCH_PUT_SYNC");
class PtracerFormatParser {
public:
    struct TracepointValues {
        double p50_{0.0};
        double p99_{0.0};
        double p999_{0.0};
        double avg_{0.0};
        double max_{0.0};
        bool valid_{false};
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

    double GetP50(const std::string &tpName)  const { return GetValues(tpName).p50_; }
    double GetP99(const std::string &tpName)  const { return GetValues(tpName).p99_; }
    double GetP999(const std::string &tpName) const { return GetValues(tpName).p999_; }
    double GetAvg(const std::string &tpName)  const { return GetValues(tpName).avg_; }
    double GetMax(const std::string &tpName)  const { return GetValues(tpName).max_; }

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
                // Header 行由 HeaderString() 生成: "TIME NAME BEGIN ...", 共 11 列, 以 "TIME" 起始.
                // 数据行由 CurrentTimeString()+ToTotalString() 组成, 首列为日期 "YYYY-MM-DD", 共 12 列.
                // 按空格分割后, header 第二列为字面量 "NAME", 数据行第二列为时间 "HH:MM:SS".
                auto headerTokens = SplitLine(line);
                if (headerTokens.size() >= 2 && headerTokens[1] == "NAME") {
                    continue;
                }
            }

            auto tokens = SplitLine(line);
            // 需要至少 12 列: DATE(0) TIME(1) NAME(2) ... P50(7) P99(8) P999(9) AVG(10) MAX(11)
            if (tokens.size() < 12) {
                continue;
            }

            TracepointValues vals;
            vals.p50_  = SafeStod(tokens[7]);
            vals.p99_  = SafeStod(tokens[8]);
            vals.p999_ = SafeStod(tokens[9]);
            vals.avg_   = SafeStod(tokens[10]);
            vals.max_   = SafeStod(tokens[11]);
            vals.valid_ = true;

            const std::string &name = tokens[2];
            values_[name] = vals;
        }
    }

    std::unordered_map<std::string, TracepointValues> values_;
};

} // namespace mmc
} // namespace ock

#endif // MMC_CLIENT_METRICS_H
