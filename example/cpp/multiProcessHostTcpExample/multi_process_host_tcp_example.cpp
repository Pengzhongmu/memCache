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
#include <fstream>
#include <iostream>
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
constexpr int CHILD_SETUP_ERROR = -4;
constexpr char PROTOCOL_CONFIG_KEY[] = "ock.mmc.local_service.protocol";
constexpr char HOST_TCP_PROTOCOL[] = "host_tcp";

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
    std::cerr << "Usage: " << programName << " <processCount> <deviceIdStart> <loopCount>\n"
              << "  processCount  : positive integer, number of child processes per round\n"
              << "  deviceIdStart : non-negative integer, starting device ID\n"
              << "  loopCount     : positive integer, number of rounds to execute\n"
              << std::endl;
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

bool ValidateHostTcpConfig()
{
    const char *configPath = std::getenv("MMC_LOCAL_CONFIG_PATH");
    if (configPath == nullptr || std::strlen(configPath) == 0U) {
        HTE_LOG_ERROR("MMC_LOCAL_CONFIG_PATH is not set. This example requires a host_tcp local config file.");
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

        const auto trim = [](std::string value) {
            size_t begin = 0;
            while (begin < value.size() &&
                   std::isspace(static_cast<unsigned char>(value[begin])) != 0) {
                ++begin;
            }
            size_t end = value.size();
            while (end > begin &&
                   std::isspace(static_cast<unsigned char>(value[end - 1])) != 0) {
                --end;
            }
            return value.substr(begin, end - begin);
        };

        line = trim(line);
        if (line.empty()) {
            continue;
        }

        const auto separatorPos = line.find('=');
        if (separatorPos == std::string::npos) {
            continue;
        }

        const std::string key = trim(line.substr(0, separatorPos));
        const std::string valStr = trim(line.substr(separatorPos + 1));
        if (key == PROTOCOL_CONFIG_KEY) {
            protocolValue = valStr;
            protocolFound = true;
        }
    }

    if (!protocolFound) {
        HTE_LOG_ERROR("Config " << configPath << " does not contain " << PROTOCOL_CONFIG_KEY << ".");
        return false;
    }

    if (protocolValue != HOST_TCP_PROTOCOL) {
        HTE_LOG_ERROR("Config " << configPath << " is configured with protocol " << protocolValue << " instead of "
                                << HOST_TCP_PROTOCOL << ".");
        return false;
    }

    HTE_LOG_INFO("Validated host_tcp protocol from " << configPath);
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
        result.errorCode = CHILD_SETUP_ERROR;
        write(writeFd, &result, sizeof(result));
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

void RunChild(const uint32_t deviceId, const int writeFd)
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
        result.errorCode = -2;
        write(writeFd, &result, sizeof(result));
        close(writeFd);
        _exit(1);
    }

    const int initRet = store->Init(deviceId);
    if (initRet != 0) {
        HTE_LOG_ERROR("Child PID=" << getpid() << " Init failed (deviceId=" << deviceId << ", error=" << initRet
                                   << ")");
        result.errorCode = initRet;
        write(writeFd, &result, sizeof(result));
        close(writeFd);
        _exit(1);
    }

    HTE_LOG_INFO("Child PID=" << getpid() << " Init success (deviceId=" << deviceId << ")");
    result.success = 1;
    result.errorCode = 0;
    write(writeFd, &result, sizeof(result));
    close(writeFd);

    HTE_LOG_INFO("Child PID=" << getpid() << " will stay alive for up to " << CHILD_MAX_HOLD_SEC
                              << " seconds unless terminated earlier by parent");
    (void)sleep(CHILD_MAX_HOLD_SEC);
    HTE_LOG_INFO("Child PID=" << getpid() << " reached max hold time and will exit");
    _exit(0);
}

RoundResult RunRound(const uint32_t roundIndex, const uint32_t totalRounds, const uint32_t processCount,
                     const uint32_t deviceIdStart)
{
    if (ParentExitRequested()) {
        HTE_LOG_ERROR("Round " << (roundIndex + 1) << "/" << totalRounds
                               << " skipped because parent termination was requested");
        return RoundResult::INTERRUPTED;
    }

    HTE_LOG_INFO("========== Round " << (roundIndex + 1) << "/" << totalRounds << " started ==========");
    HTE_LOG_INFO("Forking " << processCount << " child processes (deviceId: " << deviceIdStart << " to "
                            << (deviceIdStart + processCount - 1) << ")");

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
            RunChild(deviceId, pipeFds[1]);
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
                    children[i].result.errorCode = -3;
                    children[i].resultReceived = true;
                    resultsReceived++;
                    failCount++;
                    HTE_LOG_ERROR("Child PID=" << children[i].pid << " pipe closed unexpectedly");
                }
            } else if ((pollFds[i].revents & (POLLHUP | POLLERR)) != 0) {
                children[i].result.success = 0;
                children[i].result.errorCode = -3;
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

    const bool roundSuccess = (failCount == 0);
    if (roundSuccess) {
        HTE_LOG_INFO("All child processes initialized successfully. Holding for " << SUCCESS_HOLD_SEC
                                                                                  << " seconds before termination.");
        if (!SleepWithParentExitCheck(SUCCESS_HOLD_SEC)) {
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

} // namespace

int main(int argc, char *argv[])
{
    if (argc != 4) {
        PrintUsage(argv[0]);
        return 1;
    }

    uint32_t processCount = 0;
    uint32_t deviceIdStart = 0;
    uint32_t loopCount = 0;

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

    HTE_LOG_INFO("Configuration: processCount=" << processCount << ", deviceIdStart=" << deviceIdStart
                                                << ", loopCount=" << loopCount);

    if (!RegisterParentSignalHandlers()) {
        HTE_LOG_ERROR("Failed to register parent signal handlers");
        return 1;
    }

    if (!ValidateHostTcpConfig()) {
        return 1;
    }

    uint32_t successRounds = 0;
    uint32_t failedRounds = 0;
    bool interrupted = false;

    for (uint32_t round = 0; round < loopCount; ++round) {
        const RoundResult roundResult = RunRound(round, loopCount, processCount, deviceIdStart);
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

    interrupted = interrupted || ParentExitRequested();
    HTE_LOG_INFO("==========================================");
    HTE_LOG_INFO("Summary: " << successRounds << " success / " << failedRounds << " failed / "
                             << (interrupted ? "interrupted" : "not interrupted") << " out of " << loopCount
                             << " rounds");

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
