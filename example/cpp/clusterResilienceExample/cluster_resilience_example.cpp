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

#if defined(__linux__)
#include <sys/prctl.h>
#endif
#include <sys/types.h>
#include <sys/wait.h>
#include <poll.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "mmcache.h"

using namespace ock::mmc;

#define HTE_LOG_INFO(message)  std::cout << "[INFO] " << message << std::endl
#define HTE_LOG_ERROR(message) std::cerr << "[ERROR] " << message << std::endl

namespace {

constexpr int INIT_TIMEOUT_SEC = 60;
constexpr int SUCCESS_HOLD_SEC = 10;
constexpr int CHILD_MAX_HOLD_SEC = 120;
constexpr int SIGTERM_WAIT_SEC = 1;
constexpr char PROTOCOL_CONFIG_KEY[] = "ock.mmc.local_service.protocol";
constexpr char TRACE_POINT_CONFIG_PREFIX[] = "/tmp/mf_failpoints_";

// Error codes for child process failures
constexpr int32_t ERR_CHILD_SETUP = -4;
constexpr int32_t ERR_CREATE_OBJECT_STORE = -2;
constexpr int32_t ERR_PIPE_CLOSED = -3;

volatile std::sig_atomic_t g_parentExitSignal = 0;
pid_t g_parentPid = -1;

struct InitResult {
    int32_t success;
    int32_t errorCode;
};

struct ChildProcess {
    pid_t pid;
    int pipeFd;
    uint32_t deviceId;
    bool resultReceived;
    InitResult result;
};

enum class RoundResult : uint8_t {
    SUCCESS = 0,
    FAILED = 1,
    INTERRUPTED = 2,
};

enum class RestartMode : uint8_t {
    FULL = 0,
    REINIT = 1,
};

struct TimingStats {
    uint32_t count = 0;
    double sumMs = 0.0;
    double minMs = std::numeric_limits<double>::max();
    double maxMs = 0.0;
};

struct GlobalStats {
    TimingStats initStats;
    TimingStats teardownStats;
};

GlobalStats g_stats;
std::string g_tracePointConfigSourcePath;
std::string g_tracePointConfigContent;
bool g_tracePointConfigEnabled = false;

std::string TrimString(const std::string &value)
{
    size_t begin = 0;
    while (begin < value.size() && std::isspace(static_cast<unsigned char>(value[begin])) != 0) {
        ++begin;
    }
    size_t end = value.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(value[end - 1])) != 0) {
        --end;
    }
    return value.substr(begin, end - begin);
}

std::string GetTracePointConfigPath(const pid_t pid)
{
    return std::string(TRACE_POINT_CONFIG_PREFIX) + std::to_string(pid) + ".conf";
}

void RemoveTracePointConfigFile(const pid_t pid)
{
    if (pid <= 0) {
        return;
    }
    (void)std::remove(GetTracePointConfigPath(pid).c_str());
}

bool InitializeTracePointConfig(const char *configPath, std::string &error)
{
    g_tracePointConfigSourcePath.clear();
    g_tracePointConfigContent.clear();
    g_tracePointConfigEnabled = false;

    if (configPath == nullptr) {
        return true;
    }

    const std::string trimmedPath = TrimString(configPath);
    if (trimmedPath.empty()) {
        return true;
    }

    std::ifstream input(trimmedPath, std::ios::in);
    if (!input.is_open()) {
        error = "Failed to open trace point config file: " + trimmedPath;
        return false;
    }

    std::ostringstream buffer;
    buffer << input.rdbuf();
    if (!input.good() && !input.eof()) {
        error = "Failed to read trace point config file: " + trimmedPath;
        return false;
    }

    g_tracePointConfigSourcePath = trimmedPath;
    g_tracePointConfigContent = buffer.str();
    g_tracePointConfigEnabled = true;
    return true;
}

bool PrepareTracePointConfigForCurrentProcess()
{
    const std::string configPath = GetTracePointConfigPath(getpid());
    if (!g_tracePointConfigEnabled) {
        return true;
    }

    if (g_tracePointConfigContent.empty()) {
        (void)std::remove(configPath.c_str());
        return true;
    }

    std::ofstream output(configPath, std::ios::out | std::ios::trunc);
    if (!output.is_open()) {
        HTE_LOG_ERROR("Child PID=" << getpid() << " failed to open trace point config " << configPath);
        return false;
    }

    output << g_tracePointConfigContent;
    output.flush();
    if (!output.good()) {
        HTE_LOG_ERROR("Child PID=" << getpid() << " failed to write trace point config " << configPath);
        return false;
    }

    HTE_LOG_INFO("Child PID=" << getpid() << " copied trace point config from " << g_tracePointConfigSourcePath
                              << " to " << configPath);
    return true;
}

bool PrepareTracePointConfigForCurrentProcess(const bool enableFaultInjection)
{
    if (!enableFaultInjection) {
        RemoveTracePointConfigFile(getpid());
        return true;
    }
    return PrepareTracePointConfigForCurrentProcess();
}

void UpdateStats(TimingStats &stats, double elapsedMs)
{
    stats.count++;
    stats.sumMs += elapsedMs;
    if (elapsedMs < stats.minMs) {
        stats.minMs = elapsedMs;
    }
    if (elapsedMs > stats.maxMs) {
        stats.maxMs = elapsedMs;
    }
}

void PrintStats(RestartMode mode)
{
    HTE_LOG_INFO("========== Timing Statistics ==========");

    if (g_stats.initStats.count > 0) {
        const double avgMs = g_stats.initStats.sumMs / g_stats.initStats.count;
        HTE_LOG_INFO("Init: count=" << g_stats.initStats.count << ", avg=" << avgMs
                                    << "ms, min=" << g_stats.initStats.minMs << "ms, max=" << g_stats.initStats.maxMs
                                    << "ms, total=" << g_stats.initStats.sumMs << "ms");
    } else {
        HTE_LOG_INFO("Init: no data collected");
    }

    if (mode == RestartMode::REINIT) {
        if (g_stats.teardownStats.count > 0) {
            const double avgMs = g_stats.teardownStats.sumMs / g_stats.teardownStats.count;
            HTE_LOG_INFO("TearDown: count=" << g_stats.teardownStats.count << ", avg=" << avgMs << "ms, min="
                                            << g_stats.teardownStats.minMs << "ms, max=" << g_stats.teardownStats.maxMs
                                            << "ms, total=" << g_stats.teardownStats.sumMs << "ms");
        } else {
            HTE_LOG_INFO("TearDown: no data collected");
        }
    }

    HTE_LOG_INFO("========================================");
}

void ParentSignalHandler(const int signalNumber)
{
    if (g_parentExitSignal == 0) {
        g_parentExitSignal = signalNumber;
    }
}

bool ParentExitRequested()
{
    return g_parentExitSignal != 0;
}

bool UpdateSignalHandler(const int signalNumber, void (*handler)(int))
{
    struct sigaction action {};
    action.sa_handler = handler;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0;
    return sigaction(signalNumber, &action, nullptr) == 0;
}

bool RestoreDefaultSignalHandler(const int signalNumber)
{
    return UpdateSignalHandler(signalNumber, SIG_DFL);
}

bool RegisterParentSignalHandlers()
{
    g_parentPid = getpid();
    return UpdateSignalHandler(SIGINT, ParentSignalHandler) && UpdateSignalHandler(SIGTERM, ParentSignalHandler) &&
           UpdateSignalHandler(SIGHUP, ParentSignalHandler);
}

void RestoreChildSignalHandlers()
{
    (void)RestoreDefaultSignalHandler(SIGINT);
    (void)RestoreDefaultSignalHandler(SIGTERM);
    (void)RestoreDefaultSignalHandler(SIGHUP);
}

bool SleepWithParentExitCheck(unsigned int sleepSec)
{
    unsigned int remaining = sleepSec;
    while (remaining > 0U) {
        remaining = sleep(remaining);
        if (ParentExitRequested()) {
            return false;
        }
    }
    return true;
}

void ReRaiseParentExitSignal()
{
    if (!ParentExitRequested()) {
        return;
    }

    const int signalNumber = g_parentExitSignal;
    g_parentExitSignal = 0;
    (void)RestoreDefaultSignalHandler(signalNumber);
    raise(signalNumber);
}

void PrintUsage(const char *programName)
{
    std::cerr << "Usage: " << programName
              << " <processCount> <deviceIdStart> <loopCount> <sleepSec> <restartMode> [tracePointConfigPath]\n"
              << "  processCount  : positive integer, number of child processes per round\n"
              << "  deviceIdStart : non-negative integer, starting device ID\n"
              << "  loopCount     : positive integer, number of rounds to execute\n"
              << "  sleepSec      : non-negative integer, seconds to sleep after successful round\n"
              << "  restartMode   : 'full' (kill and re-fork) or 'reinit' (TearDown and re-Init)\n"
              << "  tracePointConfigPath : optional TracePoint config file copied before child Init\n"
              << std::endl;
}

bool ParseRestartMode(const char *str, RestartMode &mode)
{
    if (str == nullptr) {
        return false;
    }
    if (std::strcmp(str, "full") == 0) {
        mode = RestartMode::FULL;
        return true;
    }
    if (std::strcmp(str, "reinit") == 0) {
        mode = RestartMode::REINIT;
        return true;
    }
    return false;
}

bool ParseUint32(const char *str, uint32_t &value, bool allowZero)
{
    if (str == nullptr || *str == '\0') {
        return false;
    }

    char *endPtr = nullptr;
    errno = 0;
    const unsigned long parsed = std::strtoul(str, &endPtr, 10);

    if (errno != 0 || endPtr == str || *endPtr != '\0') {
        return false;
    }
    if (parsed > UINT32_MAX) {
        return false;
    }
    if (!allowZero && parsed == 0) {
        return false;
    }

    value = static_cast<uint32_t>(parsed);
    return true;
}

bool ValidateLocalConfig()
{
    const char *configPath = std::getenv("MMC_LOCAL_CONFIG_PATH");
    if (configPath == nullptr || std::strlen(configPath) == 0U) {
        HTE_LOG_ERROR("MMC_LOCAL_CONFIG_PATH is not set.");
        return false;
    }

    std::ifstream input(configPath);
    if (!input.is_open()) {
        HTE_LOG_ERROR("Failed to open MMC_LOCAL_CONFIG_PATH: " << configPath);
        return false;
    }

    std::string line;
    std::string protocolValue;
    bool protocolFound = false;
    while (std::getline(input, line)) {
        const auto commentPos = line.find('#');
        if (commentPos != std::string::npos) {
            line = line.substr(0, commentPos);
        }

        line = TrimString(line);
        if (line.empty()) {
            continue;
        }

        const auto separatorPos = line.find('=');
        if (separatorPos == std::string::npos) {
            continue;
        }

        const std::string key = TrimString(line.substr(0, separatorPos));
        const std::string valStr = TrimString(line.substr(separatorPos + 1));
        if (key == PROTOCOL_CONFIG_KEY) {
            protocolValue = valStr;
            protocolFound = true;
        }
    }

    if (!protocolFound) {
        HTE_LOG_INFO("Config " << configPath << " does not contain " << PROTOCOL_CONFIG_KEY
                               << "; continue with the configured defaults.");
        return true;
    }

    HTE_LOG_INFO("Detected local protocol '" << protocolValue << "' from " << configPath);
    return true;
}

void TerminateChildren(std::vector<ChildProcess> &children)
{
    for (auto &child : children) {
        if (child.pid > 0) {
            kill(child.pid, SIGTERM);
        }
        if (child.pipeFd >= 0) {
            close(child.pipeFd);
            child.pipeFd = -1;
        }
    }

    (void)sleep(SIGTERM_WAIT_SEC);

    for (auto &child : children) {
        if (child.pid > 0) {
            int status = 0;
            pid_t ret = -1;
            do {
                ret = waitpid(child.pid, &status, WNOHANG);
            } while (ret < 0 && errno == EINTR);
            if (ret == 0) {
                (void)kill(child.pid, SIGKILL);
                do {
                    ret = waitpid(child.pid, &status, 0);
                } while (ret < 0 && errno == EINTR);
            }
            RemoveTracePointConfigFile(child.pid);
            child.pid = -1;
        }
    }
}

bool PrepareChildProcess(InitResult &result, const int writeFd)
{
    RestoreChildSignalHandlers();

#if defined(__linux__)
    if (prctl(PR_SET_PDEATHSIG, SIGTERM) != 0) {
        HTE_LOG_ERROR("Child PID=" << getpid() << " failed to set parent-death signal: " << strerror(errno));
        result.errorCode = ERR_CHILD_SETUP;
        (void)write(writeFd, &result, sizeof(result));
        close(writeFd);
        return false;
    }

    if (getppid() != g_parentPid) {
        HTE_LOG_ERROR("Child PID=" << getpid() << " detected parent already exited before init");
        close(writeFd);
        return false;
    }
#endif

    return true;
}

void RunChild(const uint32_t deviceId, const bool enableFaultInjection, const int writeFd)
{
    InitResult result{};
    result.success = 0;
    result.errorCode = -1;

    if (!PrepareChildProcess(result, writeFd)) {
        _exit(1);
    }

    auto store = ObjectStore::CreateObjectStore();
    if (store == nullptr) {
        HTE_LOG_ERROR("Child PID=" << getpid() << " failed to create ObjectStore (deviceId=" << deviceId << ")");
        result.errorCode = ERR_CREATE_OBJECT_STORE;
        (void)write(writeFd, &result, sizeof(result));
        close(writeFd);
        _exit(1);
    }

    if (!PrepareTracePointConfigForCurrentProcess(enableFaultInjection)) {
        result.errorCode = ERR_CHILD_SETUP;
        (void)write(writeFd, &result, sizeof(result));
        close(writeFd);
        _exit(1);
    }

    const int initRet = store->Init(deviceId);
    if (initRet != 0) {
        HTE_LOG_ERROR("Child PID=" << getpid() << " Init failed (deviceId=" << deviceId << ", error=" << initRet
                                   << ")");
        result.errorCode = initRet;
        (void)write(writeFd, &result, sizeof(result));
        close(writeFd);
        _exit(1);
    }

    HTE_LOG_INFO("Child PID=" << getpid() << " Init success (deviceId=" << deviceId << ")");
    result.success = 1;
    result.errorCode = 0;
    (void)write(writeFd, &result, sizeof(result));
    close(writeFd);

    HTE_LOG_INFO("Child PID=" << getpid() << " will stay alive for up to " << CHILD_MAX_HOLD_SEC
                              << " seconds unless terminated earlier by parent");
    (void)sleep(CHILD_MAX_HOLD_SEC);
    HTE_LOG_INFO("Child PID=" << getpid() << " reached max hold time and will exit");
    _exit(0);
}

double GetCurrentTimeMs()
{
    struct timespec ts {};
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        HTE_LOG_ERROR("clock_gettime failed: " << strerror(errno));
        return 0.0;
    }
    return static_cast<double>(ts.tv_sec) * 1000.0 + static_cast<double>(ts.tv_nsec) / 1000000.0;
}

RoundResult RunRound(const uint32_t roundIndex, const uint32_t totalRounds, const uint32_t processCount,
                     const uint32_t deviceIdStart, const uint32_t sleepSec)
{
    if (ParentExitRequested()) {
        HTE_LOG_ERROR("Round " << (roundIndex + 1) << "/" << totalRounds
                               << " skipped because parent termination was requested");
        return RoundResult::INTERRUPTED;
    }

    HTE_LOG_INFO("========== Round " << (roundIndex + 1) << "/" << totalRounds << " started ==========");
    HTE_LOG_INFO("Forking " << processCount << " child processes (deviceId: " << deviceIdStart << " to "
                            << (deviceIdStart + processCount - 1) << ")");

    const double initStartMs = GetCurrentTimeMs();
    std::vector<ChildProcess> children(processCount);
    bool forkFailed = false;
    bool interruptedByParent = false;

    for (uint32_t i = 0; i < processCount; ++i) {
        if (ParentExitRequested()) {
            interruptedByParent = true;
            forkFailed = true;
            break;
        }

        int pipeFds[2];
        if (pipe(pipeFds) < 0) {
            HTE_LOG_ERROR("Failed to create pipe for child " << i << ": " << strerror(errno));
            forkFailed = true;
            break;
        }

        const uint32_t deviceId = deviceIdStart + i;
        const pid_t pid = fork();

        if (pid < 0) {
            HTE_LOG_ERROR("Failed to fork child " << i << ": " << strerror(errno));
            close(pipeFds[0]);
            close(pipeFds[1]);
            forkFailed = true;
            break;
        }

        if (pid == 0) {
            close(pipeFds[0]);
            RunChild(deviceId, i == 0, pipeFds[1]);
            _exit(1);
        }

        close(pipeFds[1]);
        children[i].pid = pid;
        children[i].pipeFd = pipeFds[0];
        children[i].deviceId = deviceId;
        children[i].resultReceived = false;
        HTE_LOG_INFO("Child PID=" << pid << " assigned deviceId=" << deviceId);
    }

    if (forkFailed) {
        TerminateChildren(children);
        if (interruptedByParent || ParentExitRequested()) {
            HTE_LOG_ERROR("Round " << (roundIndex + 1) << "/" << totalRounds
                                   << ": interrupted before all child processes were forked");
        } else {
            HTE_LOG_ERROR("Round " << (roundIndex + 1) << "/" << totalRounds << ": FAILED (fork error)");
        }
        HTE_LOG_INFO("========== Round " << (roundIndex + 1) << "/" << totalRounds << " finished ==========");
        return interruptedByParent || ParentExitRequested() ? RoundResult::INTERRUPTED : RoundResult::FAILED;
    }

    std::vector<struct pollfd> pollFds(processCount);
    for (uint32_t i = 0; i < processCount; ++i) {
        pollFds[i].fd = children[i].pipeFd;
        pollFds[i].events = POLLIN;
        pollFds[i].revents = 0;
    }

    uint32_t resultsReceived = 0;
    uint32_t successCount = 0;
    uint32_t failCount = 0;
    const int timeoutMs = INIT_TIMEOUT_SEC * 1000;

    while (resultsReceived < processCount) {
        const int ret = poll(pollFds.data(), pollFds.size(), timeoutMs);

        if (ret < 0) {
            if (errno == EINTR) {
                if (ParentExitRequested()) {
                    HTE_LOG_ERROR("Parent termination signal received while waiting for child init results");
                    break;
                }
                continue;
            }
            HTE_LOG_ERROR("poll() failed: " << strerror(errno));
            break;
        }

        if (ret == 0) {
            HTE_LOG_ERROR("Timeout waiting for child processes");
            break;
        }

        for (uint32_t i = 0; i < processCount; ++i) {
            if (children[i].resultReceived) {
                continue;
            }

            if ((pollFds[i].revents & POLLIN) != 0) {
                InitResult result{};
                const ssize_t bytesRead = read(children[i].pipeFd, &result, sizeof(result));

                if (bytesRead == sizeof(result)) {
                    children[i].result = result;
                    children[i].resultReceived = true;
                    resultsReceived++;

                    if (result.success != 0) {
                        successCount++;
                    } else {
                        failCount++;
                    }
                } else if (bytesRead == 0 || (pollFds[i].revents & (POLLHUP | POLLERR)) != 0) {
                    children[i].result.success = 0;
                    children[i].result.errorCode = ERR_PIPE_CLOSED;
                    children[i].resultReceived = true;
                    resultsReceived++;
                    failCount++;
                    HTE_LOG_ERROR("Child PID=" << children[i].pid << " pipe closed unexpectedly");
                }
            } else if ((pollFds[i].revents & (POLLHUP | POLLERR)) != 0) {
                children[i].result.success = 0;
                children[i].result.errorCode = ERR_PIPE_CLOSED;
                children[i].resultReceived = true;
                resultsReceived++;
                failCount++;
                HTE_LOG_ERROR("Child PID=" << children[i].pid << " pipe error");
            }

            pollFds[i].fd = children[i].resultReceived ? -1 : children[i].pipeFd;
        }

        if (ParentExitRequested()) {
            HTE_LOG_ERROR("Parent termination signal received during child init processing");
            break;
        }
    }

    const uint32_t unreported = processCount - resultsReceived;
    if (unreported > 0) {
        failCount += unreported;
        HTE_LOG_ERROR(unreported << " child process(es) did not report results (timeout or error)");
    }

    const double initEndMs = GetCurrentTimeMs();
    const double initElapsedMs = initEndMs - initStartMs;

    const bool roundSuccess = (failCount == 0);
    if (roundSuccess) {
        UpdateStats(g_stats.initStats, initElapsedMs);
        HTE_LOG_INFO("All child processes initialized successfully. Holding for " << sleepSec
                                                                                  << " seconds before termination.");
        if (!SleepWithParentExitCheck(sleepSec)) {
            HTE_LOG_ERROR("Parent termination signal received during success hold window");
        }
    }

    TerminateChildren(children);

    if (ParentExitRequested()) {
        HTE_LOG_ERROR("Round " << (roundIndex + 1) << "/" << totalRounds
                               << ": interrupted by parent termination signal");
        HTE_LOG_INFO("========== Round " << (roundIndex + 1) << "/" << totalRounds << " finished ==========");
        return RoundResult::INTERRUPTED;
    }

    if (roundSuccess) {
        HTE_LOG_INFO("Round " << (roundIndex + 1) << "/" << totalRounds << ": SUCCESS (" << processCount << "/"
                              << processCount << " processes initialized)");
    } else {
        HTE_LOG_ERROR("Round " << (roundIndex + 1) << "/" << totalRounds << ": FAILED (" << failCount << "/"
                               << processCount << " processes failed)");
    }
    HTE_LOG_INFO("========== Round " << (roundIndex + 1) << "/" << totalRounds << " finished ==========");

    return roundSuccess ? RoundResult::SUCCESS : RoundResult::FAILED;
}

enum class ChildCommand : uint8_t {
    INIT = 0,
    TEARDOWN = 1,
    EXIT = 2,
};

struct ChildCommandResult {
    int32_t success;
    int32_t errorCode;
};

struct ReinitChildProcess {
    pid_t pid = -1;
    int readFd = -1;
    int writeFd = -1;
    uint32_t deviceId = 0;
};

void RunReinitChild(const uint32_t deviceId, const bool enableFaultInjection, const int readFd, const int writeFd)
{
    RestoreChildSignalHandlers();

#if defined(__linux__)
    if (prctl(PR_SET_PDEATHSIG, SIGTERM) != 0) {
        HTE_LOG_ERROR("Child PID=" << getpid() << " failed to set parent-death signal: " << strerror(errno));
        ChildCommandResult result{0, ERR_CHILD_SETUP};
        (void)write(writeFd, &result, sizeof(result));
        close(readFd);
        close(writeFd);
        _exit(1);
    }

    if (getppid() != g_parentPid) {
        HTE_LOG_ERROR("Child PID=" << getpid() << " detected parent already exited before init");
        close(readFd);
        close(writeFd);
        _exit(1);
    }
#endif

    std::shared_ptr<ObjectStore> store = nullptr;
    bool initialized = false;
    while (true) {
        ChildCommand cmd;
        const ssize_t bytesRead = read(readFd, &cmd, sizeof(cmd));
        if (bytesRead != sizeof(cmd)) {
            HTE_LOG_ERROR("Child PID=" << getpid() << " failed to read command from parent");
            break;
        }

        ChildCommandResult result{0, 0};

        if (cmd == ChildCommand::EXIT) {
            HTE_LOG_INFO("Child PID=" << getpid() << " received EXIT command");
            break;
        } else if (cmd == ChildCommand::INIT) {
            if (store == nullptr) {
                store = ObjectStore::CreateObjectStore();
                if (store == nullptr) {
                    HTE_LOG_ERROR("Child PID=" << getpid() << " failed to create ObjectStore");
                    result.errorCode = ERR_CREATE_OBJECT_STORE;
                    (void)write(writeFd, &result, sizeof(result));
                    continue;
                }
            }

            if (!PrepareTracePointConfigForCurrentProcess(enableFaultInjection)) {
                result.errorCode = ERR_CHILD_SETUP;
                (void)write(writeFd, &result, sizeof(result));
                continue;
            }

            const int initRet = store->Init(deviceId);
            if (initRet != 0) {
                HTE_LOG_ERROR("Child PID=" << getpid() << " Init failed (deviceId=" << deviceId << ", error=" << initRet
                                           << ")");
                result.errorCode = initRet;
            } else {
                HTE_LOG_INFO("Child PID=" << getpid() << " Init success (deviceId=" << deviceId << ")");
                result.success = 1;
                initialized = true;
            }
            (void)write(writeFd, &result, sizeof(result));
        } else if (cmd == ChildCommand::TEARDOWN) {
            if (initialized && store != nullptr) {
                (void)store->TearDown();
                store.reset();
                HTE_LOG_INFO("Child PID=" << getpid() << " TearDown complete (deviceId=" << deviceId << ")");
                initialized = false;
            }
            result.success = 1;
            (void)write(writeFd, &result, sizeof(result));
        }
    }

    if (initialized && store != nullptr) {
        (void)store->TearDown();
        store.reset();
    }

    close(readFd);
    close(writeFd);
    _exit(0);
}

void TerminateReinitChildren(std::vector<ReinitChildProcess> &children)
{
    for (auto &child : children) {
        if (child.pid > 0) {
            ChildCommand cmd = ChildCommand::EXIT;
            (void)write(child.writeFd, &cmd, sizeof(cmd));
        }
    }

    (void)sleep(SIGTERM_WAIT_SEC);

    for (auto &child : children) {
        if (child.readFd >= 0) {
            close(child.readFd);
            child.readFd = -1;
        }
        if (child.writeFd >= 0) {
            close(child.writeFd);
            child.writeFd = -1;
        }
        if (child.pid > 0) {
            int status = 0;
            pid_t ret = -1;
            do {
                ret = waitpid(child.pid, &status, WNOHANG);
            } while (ret < 0 && errno == EINTR);
            if (ret == 0) {
                (void)kill(child.pid, SIGTERM);
                (void)sleep(SIGTERM_WAIT_SEC);
                do {
                    ret = waitpid(child.pid, &status, WNOHANG);
                } while (ret < 0 && errno == EINTR);
                if (ret == 0) {
                    (void)kill(child.pid, SIGKILL);
                    do {
                        ret = waitpid(child.pid, &status, 0);
                    } while (ret < 0 && errno == EINTR);
                }
            }
            RemoveTracePointConfigFile(child.pid);
            child.pid = -1;
        }
    }
}

bool StartReinitChildren(std::vector<ReinitChildProcess> &children, const uint32_t processCount,
                         const uint32_t deviceIdStart)
{
    children.assign(processCount, ReinitChildProcess{});
    for (uint32_t i = 0; i < processCount; ++i) {
        if (ParentExitRequested()) {
            return false;
        }

        int toChildPipe[2] = {-1, -1};
        int toParentPipe[2] = {-1, -1};
        if (pipe(toChildPipe) < 0) {
            HTE_LOG_ERROR("Failed to create toChildPipe for child " << i << ": " << strerror(errno));
            return false;
        }
        if (pipe(toParentPipe) < 0) {
            HTE_LOG_ERROR("Failed to create toParentPipe for child " << i << ": " << strerror(errno));
            close(toChildPipe[0]);
            close(toChildPipe[1]);
            return false;
        }

        const uint32_t deviceId = deviceIdStart + i;
        const pid_t pid = fork();

        if (pid < 0) {
            HTE_LOG_ERROR("Failed to fork child " << i << ": " << strerror(errno));
            close(toChildPipe[0]);
            close(toChildPipe[1]);
            close(toParentPipe[0]);
            close(toParentPipe[1]);
            return false;
        }

        if (pid == 0) {
            close(toChildPipe[1]);
            close(toParentPipe[0]);
            RunReinitChild(deviceId, i == 0, toChildPipe[0], toParentPipe[1]);
            _exit(1);
        }

        close(toChildPipe[0]);
        close(toParentPipe[1]);
        children[i].pid = pid;
        children[i].readFd = toParentPipe[0];
        children[i].writeFd = toChildPipe[1];
        children[i].deviceId = deviceId;
        HTE_LOG_INFO("Child PID=" << pid << " assigned deviceId=" << deviceId);
    }

    return true;
}

bool RestartReinitChildren(std::vector<ReinitChildProcess> &children, const uint32_t processCount,
                           const uint32_t deviceIdStart, const char *reason)
{
    TerminateReinitChildren(children);
    if (ParentExitRequested()) {
        return false;
    }

    HTE_LOG_INFO("Restarting all child processes after " << reason);
    if (!StartReinitChildren(children, processCount, deviceIdStart)) {
        TerminateReinitChildren(children);
        HTE_LOG_ERROR("Failed to re-fork all children after " << reason);
        return false;
    }

    return true;
}

bool SendCommandToAll(std::vector<ReinitChildProcess> &children, ChildCommand cmd)
{
    bool allSuccess = true;
    for (auto &child : children) {
        if (child.pid > 0 && child.writeFd >= 0) {
            if (write(child.writeFd, &cmd, sizeof(cmd)) != sizeof(cmd)) {
                HTE_LOG_ERROR("Failed to send command to child PID=" << child.pid);
                allSuccess = false;
            }
        }
    }
    return allSuccess;
}

bool WaitForAllResults(std::vector<ReinitChildProcess> &children, uint32_t &successCount, uint32_t &failCount)
{
    std::vector<struct pollfd> pollFds(children.size());
    for (size_t i = 0; i < children.size(); ++i) {
        pollFds[i].fd = children[i].readFd;
        pollFds[i].events = POLLIN;
        pollFds[i].revents = 0;
    }

    std::vector<bool> received(children.size(), false);
    uint32_t resultsReceived = 0;
    const uint32_t totalChildren = static_cast<uint32_t>(children.size());
    const int timeoutMs = INIT_TIMEOUT_SEC * 1000;

    while (resultsReceived < totalChildren) {
        const int ret = poll(pollFds.data(), pollFds.size(), timeoutMs);

        if (ret < 0) {
            if (errno == EINTR) {
                if (ParentExitRequested()) {
                    return false;
                }
                continue;
            }
            HTE_LOG_ERROR("poll() failed: " << strerror(errno));
            return false;
        }

        if (ret == 0) {
            HTE_LOG_ERROR("Timeout waiting for child results");
            failCount += (totalChildren - resultsReceived);
            return false;
        }

        for (size_t i = 0; i < children.size(); ++i) {
            if (received[i]) {
                continue;
            }

            if ((pollFds[i].revents & POLLIN) != 0) {
                ChildCommandResult result{};
                const ssize_t bytesRead = read(children[i].readFd, &result, sizeof(result));

                if (bytesRead == sizeof(result)) {
                    received[i] = true;
                    resultsReceived++;
                    if (result.success != 0) {
                        successCount++;
                    } else {
                        failCount++;
                    }
                } else {
                    received[i] = true;
                    resultsReceived++;
                    failCount++;
                    HTE_LOG_ERROR("Child PID=" << children[i].pid << " pipe read error");
                }
            } else if ((pollFds[i].revents & (POLLHUP | POLLERR)) != 0) {
                received[i] = true;
                resultsReceived++;
                failCount++;
                HTE_LOG_ERROR("Child PID=" << children[i].pid << " pipe closed unexpectedly");
            }

            pollFds[i].fd = received[i] ? -1 : children[i].readFd;
        }

        if (ParentExitRequested()) {
            return false;
        }
    }

    return true;
}

RoundResult RunReinitMode(const uint32_t loopCount, const uint32_t processCount, const uint32_t deviceIdStart,
                          const uint32_t sleepSec, uint32_t &successRounds, uint32_t &failedRounds)
{
    HTE_LOG_INFO("========== Starting REINIT mode with " << loopCount << " rounds ==========");
    HTE_LOG_INFO("Forking " << processCount << " child processes (deviceId: " << deviceIdStart << " to "
                            << (deviceIdStart + processCount - 1) << ")");

    std::vector<ReinitChildProcess> children;
    if (!StartReinitChildren(children, processCount, deviceIdStart)) {
        TerminateReinitChildren(children);
        HTE_LOG_ERROR("Failed to fork all children in REINIT mode");
        return ParentExitRequested() ? RoundResult::INTERRUPTED : RoundResult::FAILED;
    }

    for (uint32_t round = 0; round < loopCount; ++round) {
        if (ParentExitRequested()) {
            TerminateReinitChildren(children);
            HTE_LOG_ERROR("REINIT mode interrupted by parent termination signal");
            return RoundResult::INTERRUPTED;
        }

        HTE_LOG_INFO("========== Round " << (round + 1) << "/" << loopCount << " started ==========");

        const double initStartMs = GetCurrentTimeMs();
        if (!SendCommandToAll(children, ChildCommand::INIT)) {
            TerminateReinitChildren(children);
            failedRounds++;
            return RoundResult::FAILED;
        }

        uint32_t successCount = 0;
        uint32_t failCount = 0;
        if (!WaitForAllResults(children, successCount, failCount)) {
            TerminateReinitChildren(children);
            if (ParentExitRequested()) {
                return RoundResult::INTERRUPTED;
            }
            failedRounds++;
            HTE_LOG_ERROR("Round " << (round + 1) << "/" << loopCount << ": FAILED");
            if (!RestartReinitChildren(children, processCount, deviceIdStart, "Init-stage failure")) {
                HTE_LOG_INFO("========== Round " << (round + 1) << "/" << loopCount << " finished ==========");
                return ParentExitRequested() ? RoundResult::INTERRUPTED : RoundResult::FAILED;
            }
            HTE_LOG_INFO("========== Round " << (round + 1) << "/" << loopCount << " finished ==========");
            continue;
        }

        const double initEndMs = GetCurrentTimeMs();
        const double initElapsedMs = initEndMs - initStartMs;

        const bool roundSuccess = (failCount == 0);
        if (roundSuccess) {
            UpdateStats(g_stats.initStats, initElapsedMs);
            HTE_LOG_INFO("All child processes initialized successfully. Holding for " << sleepSec << " seconds.");
            if (!SleepWithParentExitCheck(sleepSec)) {
                TerminateReinitChildren(children);
                HTE_LOG_ERROR("Parent termination signal received during success hold window");
                return RoundResult::INTERRUPTED;
            }

            const double teardownStartMs = GetCurrentTimeMs();
            if (!SendCommandToAll(children, ChildCommand::TEARDOWN)) {
                TerminateReinitChildren(children);
                failedRounds++;
                return RoundResult::FAILED;
            }

            uint32_t teardownSuccess = 0;
            uint32_t teardownFail = 0;
            if (!WaitForAllResults(children, teardownSuccess, teardownFail)) {
                TerminateReinitChildren(children);
                if (ParentExitRequested()) {
                    return RoundResult::INTERRUPTED;
                }
                failedRounds++;
                HTE_LOG_ERROR("Round " << (round + 1) << "/" << loopCount << ": FAILED (TearDown timeout)");
                if (!RestartReinitChildren(children, processCount, deviceIdStart, "TearDown-stage failure")) {
                    HTE_LOG_INFO("========== Round " << (round + 1) << "/" << loopCount << " finished ==========");
                    return ParentExitRequested() ? RoundResult::INTERRUPTED : RoundResult::FAILED;
                }
                HTE_LOG_INFO("========== Round " << (round + 1) << "/" << loopCount << " finished ==========");
                continue;
            }

            const double teardownEndMs = GetCurrentTimeMs();
            const double teardownElapsedMs = teardownEndMs - teardownStartMs;
            UpdateStats(g_stats.teardownStats, teardownElapsedMs);

            successRounds++;
            HTE_LOG_INFO("Round " << (round + 1) << "/" << loopCount << ": SUCCESS (" << processCount << "/"
                                  << processCount << " processes completed Init/TearDown)");
        } else {
            failedRounds++;
            HTE_LOG_ERROR("Round " << (round + 1) << "/" << loopCount << ": FAILED (" << failCount << "/"
                                   << processCount << " processes failed Init)");
            if (!RestartReinitChildren(children, processCount, deviceIdStart, "Init failure")) {
                HTE_LOG_INFO("========== Round " << (round + 1) << "/" << loopCount << " finished ==========");
                return ParentExitRequested() ? RoundResult::INTERRUPTED : RoundResult::FAILED;
            }
        }
        HTE_LOG_INFO("========== Round " << (round + 1) << "/" << loopCount << " finished ==========");
    }

    TerminateReinitChildren(children);
    HTE_LOG_INFO("========== REINIT mode completed ==========");
    return (failedRounds == 0) ? RoundResult::SUCCESS : RoundResult::FAILED;
}

} // namespace

int main(int argc, char *argv[])
{
    if (argc != 6 && argc != 7) {
        PrintUsage(argv[0]);
        return 1;
    }

    uint32_t processCount = 0;
    uint32_t deviceIdStart = 0;
    uint32_t loopCount = 0;
    uint32_t sleepSec = 0;
    RestartMode restartMode = RestartMode::FULL;
    const char *tracePointConfigPath = argc == 7 ? argv[6] : nullptr;

    if (!ParseUint32(argv[1], processCount, false)) {
        HTE_LOG_ERROR("Invalid processCount: " << argv[1] << " (must be a positive integer)");
        PrintUsage(argv[0]);
        return 1;
    }

    if (!ParseUint32(argv[2], deviceIdStart, true)) {
        HTE_LOG_ERROR("Invalid deviceIdStart: " << argv[2] << " (must be a non-negative integer)");
        PrintUsage(argv[0]);
        return 1;
    }

    if (!ParseUint32(argv[3], loopCount, false)) {
        HTE_LOG_ERROR("Invalid loopCount: " << argv[3] << " (must be a positive integer)");
        PrintUsage(argv[0]);
        return 1;
    }

    if (!ParseUint32(argv[4], sleepSec, true)) {
        HTE_LOG_ERROR("Invalid sleepSec: " << argv[4] << " (must be a non-negative integer)");
        PrintUsage(argv[0]);
        return 1;
    }

    if (!ParseRestartMode(argv[5], restartMode)) {
        HTE_LOG_ERROR("Invalid restartMode: " << argv[5] << " (must be 'full' or 'reinit')");
        PrintUsage(argv[0]);
        return 1;
    }

    const char *modeStr = (restartMode == RestartMode::FULL) ? "full" : "reinit";
    HTE_LOG_INFO("Configuration: processCount="
                 << processCount << ", deviceIdStart=" << deviceIdStart << ", loopCount=" << loopCount
                 << ", sleepSec=" << sleepSec << ", restartMode=" << modeStr
                 << ", tracePointConfigPath=" << (tracePointConfigPath == nullptr ? "<empty>" : tracePointConfigPath));

    if (!RegisterParentSignalHandlers()) {
        HTE_LOG_ERROR("Failed to register parent signal handlers");
        return 1;
    }

    if (!ValidateLocalConfig()) {
        return 1;
    }

    std::string tracePointError;
    if (!InitializeTracePointConfig(tracePointConfigPath, tracePointError)) {
        HTE_LOG_ERROR(tracePointError);
        return 1;
    }
    if (g_tracePointConfigEnabled) {
        HTE_LOG_INFO("Loaded shared trace point config from " << g_tracePointConfigSourcePath);
    }

    uint32_t successRounds = 0;
    uint32_t failedRounds = 0;
    bool interrupted = false;

    if (restartMode == RestartMode::FULL) {
        for (uint32_t round = 0; round < loopCount; ++round) {
            const RoundResult roundResult = RunRound(round, loopCount, processCount, deviceIdStart, sleepSec);
            if (roundResult == RoundResult::SUCCESS) {
                successRounds++;
            } else if (roundResult == RoundResult::FAILED) {
                failedRounds++;
            } else {
                interrupted = true;
                break;
            }

            if (ParentExitRequested()) {
                interrupted = true;
                break;
            }
        }
    } else {
        const RoundResult overallResult =
            RunReinitMode(loopCount, processCount, deviceIdStart, sleepSec, successRounds, failedRounds);
        if (overallResult == RoundResult::INTERRUPTED) {
            interrupted = true;
        }
    }

    interrupted = interrupted || ParentExitRequested();
    HTE_LOG_INFO("==========================================");
    HTE_LOG_INFO("Summary: " << successRounds << " success / " << failedRounds << " failed / "
                             << (interrupted ? "interrupted" : "not interrupted") << " out of " << loopCount
                             << " rounds");

    PrintStats(restartMode);

    if (ParentExitRequested()) {
        const int signalNumber = g_parentExitSignal;
        HTE_LOG_ERROR("Parent received termination signal " << signalNumber
                                                            << ", children were terminated before exit");
        ReRaiseParentExitSignal();
        return 128 + signalNumber;
    }

    if (failedRounds > 0) {
        HTE_LOG_ERROR("Exit code: 1 (some rounds failed)");
        return 1;
    }

    HTE_LOG_INFO("Exit code: 0 (all rounds passed)");
    return 0;
}
