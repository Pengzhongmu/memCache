#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include "mmc_logger.h"
#include "smem_bm_def.h"

namespace ock {
namespace mmc {

class MmcCopyEngine {
public:
    static MmcCopyEngine &Instance();

    // Configure copy engine from config.
    // - protocol: usually "device_sdma"/"device_rdma"/"host_rdma"/...
    // - transferEngine: "sdma" (default) or "mte"
    void Configure(const std::string &protocol, const std::string &transferEngine);

    // Apply extra flags (e.g. COPY_EXTEND_FLAG) onto caller-provided flags.
    uint32_t Apply(uint32_t flags) const;

private:
    MmcCopyEngine() = default;
    std::atomic<uint32_t> extraCopyFlags_{0};
};

} // namespace mmc
} // namespace ock

