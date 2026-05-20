/*
* Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN AS IS BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
*/

#include <atomic>
#include <chrono>
#include <thread>

#include "gtest/gtest.h"
#include "common/mmc_periodic_task.h"

using namespace ock::mmc;

class TestMmcPeriodicTask : public testing::Test {
public:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(TestMmcPeriodicTask, StartReturnsFalseWhenIntervalIsZero)
{
    MmcPeriodicTask task;
    EXPECT_FALSE(task.Start("zero_interval", 0, []() {}));
    EXPECT_FALSE(task.IsRunning());
}

TEST_F(TestMmcPeriodicTask, StartReturnsFalseWhenTaskIsEmpty)
{
    MmcPeriodicTask task;
    MmcPeriodicTask::Task emptyTask;
    EXPECT_FALSE(task.Start("empty_task", 1, emptyTask));
    EXPECT_FALSE(task.IsRunning());
}

TEST_F(TestMmcPeriodicTask, StartTwiceReturnsTrueWhenAlreadyRunning)
{
    MmcPeriodicTask task;
    std::atomic<int> counter{0};
    EXPECT_TRUE(task.Start("double_start_task", 1, [&counter]() { ++counter; }));
    EXPECT_TRUE(task.IsRunning());
    EXPECT_TRUE(task.Start("double_start_task_again", 1, [&counter]() { ++counter; }));
    task.Stop();
    EXPECT_FALSE(task.IsRunning());
    EXPECT_GE(counter.load(), 1);
}

TEST_F(TestMmcPeriodicTask, StartAndStopWorkCorrectly)
{
    MmcPeriodicTask task;
    std::atomic<int> counter{0};
    EXPECT_TRUE(task.Start("count_task", 1, [&counter]() { ++counter; }));
    EXPECT_TRUE(task.IsRunning());

    for (int i = 0; i < 20 && counter.load() == 0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    task.Stop();
    EXPECT_FALSE(task.IsRunning());
    EXPECT_GE(counter.load(), 1);
}

TEST_F(TestMmcPeriodicTask, TaskExceptionDoesNotStopTask)
{
    MmcPeriodicTask task;
    std::atomic<int> counter{0};
    EXPECT_TRUE(task.Start("throw_task", 1, [&counter]() {
        ++counter;
        if (counter.load() == 1) {
            throw std::runtime_error("expected");
        }
    }));

    for (int i = 0; i < 20 && counter.load() < 2; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    task.Stop();
    EXPECT_FALSE(task.IsRunning());
    EXPECT_GE(counter.load(), 2);
}

TEST_F(TestMmcPeriodicTask, StopWithoutStartIsSafe)
{
    MmcPeriodicTask task;
    task.Stop();
    EXPECT_FALSE(task.IsRunning());
}
