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

#ifndef MF_HYBRID_MMC_CLIENT_METRICS_H
#define MF_HYBRID_MMC_CLIENT_METRICS_H

#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

namespace ock {
namespace mmc {

/*
 * @brief Parsed latency values from a single ptracer tracepoint output line.
 *
 * Ptracer FormatString output (new format, from memfabric_hybrid p99 branch,
 * see ptracer_utils.h:146-169):
 *
 * With TIME prefix:
 *   Col  0: TIME (23 chars)
 *   Col  1: NAME (40 chars)
 *   Col  2: BEGIN
 *   Col  3: GOOD_END
 *   Col  4: BAD_END
 *   Col  5: ON_FLY
 *   Col  6: P50(us)
 *   Col  7: P99(us)
 *   Col  8: P999(us)
 *   Col  9: AVG(us)
 *   Col 10: MAX(us)
 *
 * Header line starts with "TIME" and should be skipped.
 */
struct PtracerLatency {
    double p50Us = 0.0;
    double p99Us = 0.0;
    double p999Us = 0.0;
    double avgUs = 0.0;
    double maxUs = 0.0;
    bool valid = false;
};

/*
 * @brief Utility functions for parsing ptracer_get_all_tp_string() output.
 */
class PtracerMetricsParser {
public:
    static std::vector<std::string> SplitLine(const std::string &line)
    {
        std::vector<std::string> tokens;
        std::istringstream iss(line);
        std::string token;
        while (iss >> token) {
            tokens.emplace_back(std::move(token));
        }
        return tokens;
    }

    /*
     * @brief Parse a single ptracer data line into PtracerLatency.
     *
     * Expected format (with TIME prefix): 11 columns.
     * Data columns of interest: P50(6) P99(7) P999(8) AVG(9) MAX(10)
     *
     * @return true if parsing succeeded, false otherwise.
     */
    static bool ParseLine(const std::string &line, PtracerLatency &out)
    {
        auto tokens = SplitLine(line);
        if (tokens.empty()) {
            return false;
        }

        // Determine if there's a TIME column prefix (23-char wide timestamp)
        // With TIME: 11 columns; without: 10 columns
        size_t p50Idx = 6;
        size_t p99Idx = 7;
        size_t p999Idx = 8;
        size_t avgIdx = 9;
        size_t maxIdx = 10;

        // If first token looks like a timestamp (contains '-' or ':'), shift indices
        if (tokens.size() >= 11 &&
            (tokens[0].find('-') != std::string::npos || tokens[0].find(':') != std::string::npos)) {
            // Indices already correct for TIME-prefixed format
        } else if (tokens.size() >= 10) {
            // No TIME prefix, shift indices left by 1
            p50Idx = 5;
            p99Idx = 6;
            p999Idx = 7;
            avgIdx = 8;
            maxIdx = 9;
        } else {
            return false;
        }

        out.valid = true;
        out.p50Us = SafeStod(tokens[p50Idx]);
        out.p99Us = SafeStod(tokens[p99Idx]);
        out.p999Us = SafeStod(tokens[p999Idx]);
        out.avgUs = SafeStod(tokens[avgIdx]);
        out.maxUs = SafeStod(tokens[maxIdx]);
        return true;
    }

    /*
     * @brief Extract latency values for a specific tracepoint from full ptracer output.
     */
    static bool ExtractLatency(const std::string &ptracerOutput, const std::string &tpName, PtracerLatency &out)
    {
        if (ptracerOutput.empty() || tpName.empty()) {
            return false;
        }

        std::istringstream iss(ptracerOutput);
        std::string line;
        while (std::getline(iss, line)) {
            if (line.empty()) {
                continue;
            }
            // Skip header line
            if (line.find("TIME") != std::string::npos && line.find("NAME") != std::string::npos) {
                continue;
            }
            // Check if this line contains the target tracepoint name
            if (line.find(tpName) == std::string::npos) {
                continue;
            }
            return ParseLine(line, out);
        }
        return false;
    }

private:
    static double SafeStod(const std::string &str)
    {
        try {
            return std::stod(str);
        } catch (...) {
            return 0.0;
        }
    }
};

} // namespace mmc
} // namespace ock

#endif // MF_HYBRID_MMC_CLIENT_METRICS_H
