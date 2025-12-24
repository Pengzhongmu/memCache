//
// Created by l30026942 on 25-12-7.
//

#ifndef MEMFABRIC_HYBRID_TASK_H
#define MEMFABRIC_HYBRID_TASK_H
#include <string>
#include "../3rd/json.h" // 使用 json.hpp 单头文件库

class Task {
public:
    std::string task_id;
    int64_t timestamp;

    NLOHMANN_DEFINE_TYPE_INTRUSIVE(Task, task_id, timestamp)
    virtual ~Task();
    virtual bool FillFrom(void *anyType) = 0;
    virtual std::string Serialize() = 0;
};

class ITaskHandler {
public:
    virtual ~ITaskHandler() = default;
    virtual nlohmann::json handleTask(const std::string& task) = 0; // 返回结果
};

struct TaskCmd {
    std::vector<std::string> srcRanks;
    std::unique_ptr<Task> task;
};

#endif //MEMFABRIC_HYBRID_TASK_H
