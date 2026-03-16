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

#include <sys/types.h>
#include <sys/wait.h>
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
constexpr int kDefaultWorkerCount = 4;
constexpr int kRoundCount = 2;
constexpr uint32_t kDeviceId = 0;
constexpr size_t kAlignment = 4096;
constexpr size_t kBufferSize = 1024 * 1024;
constexpr size_t kStatusDetailSize = 160;
constexpr char kProtocolConfigKey[] = "ock.mmc.local_service.protocol";
constexpr char kHostTcpProtocol[] = "host_tcp";

enum class TestCaseId : uint32_t {
    PARALLEL_INIT = 1,
    SERIAL_INIT_AND_UNINIT = 2,
};

enum class CommandType : uint32_t {
    INIT = 1,
    PUT = 2,
    GET = 3,
    UNINIT = 4,
    EXIT = 5,
};

struct CommandMessage {
    uint32_t command;
    uint32_t testCaseId;
    uint32_t round;
    uint32_t workerIndex;
};

struct StatusMessage {
    int32_t result;
    uint32_t command;
    uint32_t workerIndex;
    char detail[kStatusDetailSize];
};

struct WorkerProcess {
    int index{-1};
    pid_t pid{-1};
    int commandFd{-1};
    int statusFd{-1};
    bool active{false};
};

std::string GetTestCaseName(const TestCaseId testCaseId)
{
    if (testCaseId == TestCaseId::PARALLEL_INIT) {
        return "parallel_init";
    }
    return "serial_init_uninit";
}

std::string GetCommandName(const CommandType commandType)
{
    switch (commandType) {
        case CommandType::INIT:
            return "init";
        case CommandType::PUT:
            return "put";
        case CommandType::GET:
            return "get";
        case CommandType::UNINIT:
            return "uninit";
        case CommandType::EXIT:
            return "exit";
        default:
            return "unknown";
    }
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
        const std::string value = trim(line.substr(separatorPos + 1));
        if (key == kProtocolConfigKey) {
            protocolValue = value;
            protocolFound = true;
        }
    }

    if (!protocolFound) {
        HTE_LOG_ERROR("Config " << configPath << " does not contain " << kProtocolConfigKey << ".");
        return false;
    }

    if (protocolValue != kHostTcpProtocol) {
        HTE_LOG_ERROR("Config " << configPath << " is configured with protocol " << protocolValue
                                << " instead of " << kHostTcpProtocol << ".");
        return false;
    }

    HTE_LOG_INFO("Validated host_tcp protocol from " << configPath);
    return true;
}

bool WriteFull(const int fd, const void *buffer, const size_t size)
{
    const auto *data = static_cast<const uint8_t *>(buffer);
    size_t written = 0;
    while (written < size) {
        const ssize_t ret = write(fd, data + written, size - written);
        if (ret < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        written += static_cast<size_t>(ret);
    }
    return true;
}

bool ReadFull(const int fd, void *buffer, const size_t size)
{
    auto *data = static_cast<uint8_t *>(buffer);
    size_t readSize = 0;
    while (readSize < size) {
        const ssize_t ret = read(fd, data + readSize, size - readSize);
        if (ret == 0) {
            return false;
        }
        if (ret < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        readSize += static_cast<size_t>(ret);
    }
    return true;
}

void CloseFd(const int fd)
{
    if (fd >= 0) {
        (void)close(fd);
    }
}

std::string BuildWorkerKey(const TestCaseId testCaseId, const uint32_t round, const uint32_t workerIndex)
{
    return "host_tcp_" + GetTestCaseName(testCaseId) + "_round_" + std::to_string(round) + "_worker_" +
           std::to_string(workerIndex);
}

class WorkerSession {
public:
    explicit WorkerSession(const int workerIndex) : workerIndex_(workerIndex)
    {
    }

    ~WorkerSession()
    {
        Shutdown();
        FreeBuffers();
    }

    StatusMessage Execute(const CommandMessage &command)
    {
        StatusMessage status{};
        status.result = 0;
        status.command = command.command;
        status.workerIndex = static_cast<uint32_t>(workerIndex_);
        std::snprintf(status.detail, sizeof(status.detail), "ok");

        switch (static_cast<CommandType>(command.command)) {
            case CommandType::INIT:
                HandleInit(command, status);
                break;
            case CommandType::PUT:
                HandlePut(status);
                break;
            case CommandType::GET:
                HandleGet(status);
                break;
            case CommandType::UNINIT:
                HandleUninit(status);
                break;
            case CommandType::EXIT:
                Shutdown();
                break;
            default:
                SetError(status, "unknown command");
                break;
        }
        return status;
    }

private:
    void HandleInit(const CommandMessage &command, StatusMessage &status)
    {
        FreeBuffers();
        store_ = ObjectStore::CreateObjectStore();
        if (!store_) {
            SetError(status, "CreateObjectStore failed");
            return;
        }
        const int ret = store_->Init(kDeviceId);
        if (ret != 0) {
            SetError(status, "Init failed, ret=" + std::to_string(ret));
            store_.reset();
            return;
        }
        if (!AllocateBuffers()) {
            SetError(status, "buffer allocation failed");
            Shutdown();
            return;
        }
        key_ = BuildWorkerKey(static_cast<TestCaseId>(command.testCaseId), command.round, command.workerIndex);
        FillPutBuffer(command.round, command.workerIndex);
        initialized_ = true;
    }

    void HandlePut(StatusMessage &status)
    {
        if (!initialized_ || !store_ || putBuffer_ == nullptr) {
            SetError(status, "put before init");
            return;
        }
        const int ret = store_->PutFrom(key_, putBuffer_, kBufferSize);
        if (ret != 0) {
            SetError(status, "PutFrom failed, ret=" + std::to_string(ret));
        }
    }

    void HandleGet(StatusMessage &status)
    {
        if (!initialized_ || !store_ || getBuffer_ == nullptr) {
            SetError(status, "get before init");
            return;
        }

        std::memset(getBuffer_, 0, kBufferSize);
        const int ret = store_->GetInto(key_, getBuffer_, kBufferSize);
        if (ret != 0) {
            SetError(status, "GetInto failed, ret=" + std::to_string(ret));
            return;
        }
        if (std::memcmp(putBuffer_, getBuffer_, kBufferSize) != 0) {
            SetError(status, "GetInto data mismatch");
        }
    }

    void HandleUninit(StatusMessage &status)
    {
        if (!initialized_) {
            SetError(status, "uninit before init");
            return;
        }
        HandleUninitInternal(status);
    }

    void HandleUninitInternal(StatusMessage &status)
    {
        if (store_) {
            const int ret = store_->TearDown();
            if (ret != 0) {
                SetError(status, "TearDown failed, ret=" + std::to_string(ret));
                return;
            }
            store_.reset();
        }
        initialized_ = false;
        FreeBuffers();
    }

    bool AllocateBuffers()
    {
        putBuffer_ = std::aligned_alloc(kAlignment, kBufferSize);
        getBuffer_ = std::aligned_alloc(kAlignment, kBufferSize);
        return putBuffer_ != nullptr && getBuffer_ != nullptr;
    }

    void FillPutBuffer(const uint32_t round, const uint32_t workerIndex)
    {
        auto *data = static_cast<uint8_t *>(putBuffer_);
        const uint8_t seed = static_cast<uint8_t>((round * 17U + workerIndex * 13U + workerIndex_) % 251U);
        for (size_t i = 0; i < kBufferSize; ++i) {
            data[i] = static_cast<uint8_t>((seed + i) % 251U);
        }
    }

    void FreeBuffers()
    {
        if (putBuffer_ != nullptr) {
            std::free(putBuffer_);
            putBuffer_ = nullptr;
        }
        if (getBuffer_ != nullptr) {
            std::free(getBuffer_);
            getBuffer_ = nullptr;
        }
    }

    void Shutdown()
    {
        if (!initialized_) {
            store_.reset();
            return;
        }

        StatusMessage status{};
        status.result = 0;
        HandleUninitInternal(status);
    }

    void SetError(StatusMessage &status, const std::string &detail) const
    {
        status.result = -1;
        std::snprintf(status.detail, sizeof(status.detail), "%s", detail.c_str());
    }

    int workerIndex_{0};
    std::shared_ptr<ObjectStore> store_{nullptr};
    void *putBuffer_{nullptr};
    void *getBuffer_{nullptr};
    std::string key_{};
    bool initialized_{false};
};

int WorkerLoop(const int commandReadFd, const int statusWriteFd, const int workerIndex)
{
    WorkerSession session(workerIndex);
    while (true) {
        CommandMessage command{};
        if (!ReadFull(commandReadFd, &command, sizeof(command))) {
            return 1;
        }

        const auto commandType = static_cast<CommandType>(command.command);
        StatusMessage status = session.Execute(command);
        if (!WriteFull(statusWriteFd, &status, sizeof(status))) {
            return 1;
        }
        if (commandType == CommandType::EXIT) {
            return 0;
        }
    }
}

WorkerProcess SpawnWorker(const int workerIndex)
{
    int commandPipe[2] = {-1, -1};
    int statusPipe[2] = {-1, -1};
    if (pipe(commandPipe) != 0 || pipe(statusPipe) != 0) {
        HTE_LOG_ERROR("pipe creation failed for worker " << workerIndex << ", errno=" << errno);
        std::exit(1);
    }

    const pid_t pid = fork();
    if (pid < 0) {
        HTE_LOG_ERROR("fork failed for worker " << workerIndex << ", errno=" << errno);
        std::exit(1);
    }

    if (pid == 0) {
        CloseFd(commandPipe[1]);
        CloseFd(statusPipe[0]);
        const int ret = WorkerLoop(commandPipe[0], statusPipe[1], workerIndex);
        CloseFd(commandPipe[0]);
        CloseFd(statusPipe[1]);
        _exit(ret);
    }

    CloseFd(commandPipe[0]);
    CloseFd(statusPipe[1]);
    WorkerProcess worker{};
    worker.index = workerIndex;
    worker.pid = pid;
    worker.commandFd = commandPipe[1];
    worker.statusFd = statusPipe[0];
    worker.active = true;
    return worker;
}

bool SendCommand(const WorkerProcess &worker, const CommandType commandType, const TestCaseId testCaseId,
                 const uint32_t round)
{
    const CommandMessage command{static_cast<uint32_t>(commandType), static_cast<uint32_t>(testCaseId), round,
                                 static_cast<uint32_t>(worker.index)};
    if (!WriteFull(worker.commandFd, &command, sizeof(command))) {
        HTE_LOG_ERROR("Failed to send " << GetCommandName(commandType) << " to worker " << worker.index);
        return false;
    }
    return true;
}

bool ReceiveStatus(const WorkerProcess &worker, StatusMessage &status)
{
    if (!ReadFull(worker.statusFd, &status, sizeof(status))) {
        HTE_LOG_ERROR("Failed to receive status from worker " << worker.index);
        return false;
    }
    return true;
}

bool ExecuteWorkerCommand(const WorkerProcess &worker, const CommandType commandType, const TestCaseId testCaseId,
                          const uint32_t round)
{
    if (!SendCommand(worker, commandType, testCaseId, round)) {
        return false;
    }

    StatusMessage status{};
    if (!ReceiveStatus(worker, status)) {
        return false;
    }

    if (status.result != 0) {
        HTE_LOG_ERROR("Worker " << worker.index << " failed in " << GetCommandName(commandType) << ", round " << round
                                << ", test " << GetTestCaseName(testCaseId) << ": " << status.detail);
        return false;
    }

    HTE_LOG_INFO("Worker " << worker.index << " passed " << GetCommandName(commandType) << ", round " << round
                           << ", test " << GetTestCaseName(testCaseId));
    return true;
}

bool ExecuteParallelStage(const std::vector<WorkerProcess> &workers, const CommandType commandType,
                          const TestCaseId testCaseId, const uint32_t round)
{
    for (const auto &worker : workers) {
        if (!SendCommand(worker, commandType, testCaseId, round)) {
            return false;
        }
    }

    for (const auto &worker : workers) {
        StatusMessage status{};
        if (!ReceiveStatus(worker, status)) {
            return false;
        }
        if (status.result != 0) {
            HTE_LOG_ERROR("Worker " << worker.index << " failed in " << GetCommandName(commandType) << ", round "
                                    << round << ", test " << GetTestCaseName(testCaseId) << ": " << status.detail);
            return false;
        }
    }

    HTE_LOG_INFO("Stage " << GetCommandName(commandType) << " passed for all workers in round " << round
                          << ", test " << GetTestCaseName(testCaseId));
    return true;
}

void CloseWorkerPipes(WorkerProcess &worker)
{
    CloseFd(worker.commandFd);
    CloseFd(worker.statusFd);
    worker.commandFd = -1;
    worker.statusFd = -1;
}

void ForceKillWorker(const WorkerProcess &worker)
{
    if (worker.pid > 0) {
        (void)kill(worker.pid, SIGKILL);
    }
}

void ShutdownWorkers(std::vector<WorkerProcess> &workers)
{
    for (auto &worker : workers) {
        if (!worker.active) {
            CloseWorkerPipes(worker);
            continue;
        }
        const bool sent = SendCommand(worker, CommandType::EXIT, TestCaseId::PARALLEL_INIT, 0);
        if (!sent) {
            ForceKillWorker(worker);
        } else {
            StatusMessage status{};
            if (!ReceiveStatus(worker, status)) {
                ForceKillWorker(worker);
            }
        }
        int childStatus = 0;
        (void)waitpid(worker.pid, &childStatus, 0);
        CloseWorkerPipes(worker);
        worker.active = false;
    }
}

bool RunParallelInitScenario(const int workerCount)
{
    const TestCaseId testCaseId = TestCaseId::PARALLEL_INIT;
    HTE_LOG_INFO("Start test: " << GetTestCaseName(testCaseId) << " (N=" << workerCount << ")");
    for (uint32_t round = 1; round <= static_cast<uint32_t>(kRoundCount); ++round) {
        HTE_LOG_INFO("Round " << round << " begin for " << GetTestCaseName(testCaseId));
        std::vector<WorkerProcess> workers;
        workers.reserve(workerCount);
        for (int workerIndex = 0; workerIndex < workerCount; ++workerIndex) {
            workers.emplace_back(SpawnWorker(workerIndex));
        }

        const bool success = ExecuteParallelStage(workers, CommandType::INIT, testCaseId, round) &&
                             ExecuteParallelStage(workers, CommandType::PUT, testCaseId, round) &&
                             ExecuteParallelStage(workers, CommandType::GET, testCaseId, round) &&
                             ExecuteParallelStage(workers, CommandType::UNINIT, testCaseId, round);
        ShutdownWorkers(workers);
        if (!success) {
            HTE_LOG_ERROR("Round " << round << " failed for " << GetTestCaseName(testCaseId));
            return false;
        }
        HTE_LOG_INFO("Round " << round << " passed for " << GetTestCaseName(testCaseId));
    }
    HTE_LOG_INFO("Finished test: " << GetTestCaseName(testCaseId));
    return true;
}

bool RunSerialInitAndUninitScenario(const int workerCount)
{
    const TestCaseId testCaseId = TestCaseId::SERIAL_INIT_AND_UNINIT;
    HTE_LOG_INFO("Start test: " << GetTestCaseName(testCaseId) << " (N=" << workerCount << ")");
    for (uint32_t round = 1; round <= static_cast<uint32_t>(kRoundCount); ++round) {
        HTE_LOG_INFO("Round " << round << " begin for " << GetTestCaseName(testCaseId));
        std::vector<WorkerProcess> workers;
        workers.reserve(workerCount);
        bool success = true;

        for (int workerIndex = 0; workerIndex < workerCount; ++workerIndex) {
            workers.emplace_back(SpawnWorker(workerIndex));
            if (!ExecuteWorkerCommand(workers.back(), CommandType::INIT, testCaseId, round)) {
                success = false;
                break;
            }
        }

        if (success) {
            for (const auto &worker : workers) {
                if (!ExecuteWorkerCommand(worker, CommandType::PUT, testCaseId, round) ||
                    !ExecuteWorkerCommand(worker, CommandType::GET, testCaseId, round)) {
                    success = false;
                    break;
                }
            }
        }

        if (success) {
            for (const auto &worker : workers) {
                if (!ExecuteWorkerCommand(worker, CommandType::UNINIT, testCaseId, round)) {
                    success = false;
                    break;
                }
            }
        }

        ShutdownWorkers(workers);
        if (!success) {
            HTE_LOG_ERROR("Round " << round << " failed for " << GetTestCaseName(testCaseId));
            return false;
        }
        HTE_LOG_INFO("Round " << round << " passed for " << GetTestCaseName(testCaseId));
    }
    HTE_LOG_INFO("Finished test: " << GetTestCaseName(testCaseId));
    return true;
}
} // namespace

int main(int argc, char *argv[])
{
    if (std::signal(SIGPIPE, SIG_IGN) == SIG_ERR) {
        HTE_LOG_ERROR("Failed to ignore SIGPIPE.");
        return 1;
    }

    int workerCount = kDefaultWorkerCount;
    if (argc >= 2) {
        const int n = std::atoi(argv[1]);
        if (n <= 0) {
            HTE_LOG_ERROR("Invalid N=" << argv[1] << ". N must be a positive integer.");
            return 1;
        }
        workerCount = n;
    }
    HTE_LOG_INFO("Worker count N=" << workerCount);

    if (!ValidateHostTcpConfig()) {
        return 1;
    }

    const bool parallelSuccess = RunParallelInitScenario(workerCount);
    const bool serialSuccess = parallelSuccess && RunSerialInitAndUninitScenario(workerCount);
    if (!parallelSuccess || !serialSuccess) {
        HTE_LOG_ERROR("HOST_TCP multi process example failed.");
        return 1;
    }

    HTE_LOG_INFO("HOST_TCP multi process example finished successfully.");
    return 0;
}
