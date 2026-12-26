/**********************************************************************
MIT License

Copyright (c) 2025 Park Younghwan

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
**********************************************************************/

#include <gtest/gtest.h>
#include <thread>
#include <iostream>
#include <vector>

#include "common/threading/Runnable.hpp"

namespace common::threading::test
{
TEST(test_Runnable, run)
{
    // given
    class TestRunnable : public Runnable
    {
    public:
        bool value = false;

    private:
        auto __work() -> void override
        {
            value = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    };

    // when
    auto runnable = TestRunnable();
    auto future = runnable.run();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    const auto running = runnable.status();
    runnable.stop();
    future.wait();
    const auto stopped = runnable.status();

    // then
    ASSERT_TRUE(runnable.value);
    ASSERT_TRUE(running);
    ASSERT_FALSE(stopped);
}

TEST(test_Runnable, already_running)
{
    // given
    class TestRunnable : public Runnable
    {
    public:
        bool value = false;

    private:
        auto __work() -> void override
        {
            value = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    };

    bool exceptionRised = false;

    // when
    auto runnable = TestRunnable();
    auto future = runnable.run();
    try {
        runnable.run();
    }
    catch(const AlreadyRunningException&) {
        exceptionRised = true;
    }
    runnable.stop();
    future.wait();

    // then
    ASSERT_TRUE(exceptionRised);
}

TEST(test_ActiveRunnable, run_with_data_type_and_return_type)
{
    // given
    class TestRunnable : public ActiveRunnable<int32_t, int32_t>
    {
    public:
        int32_t _last = -1;

    private:
        auto __work(int32_t&& data) -> int32_t override
        {
            _last = data;
            return _last;
        }
    };

    const std::vector<int32_t> dataList = {0, 1, 2, 3, 4, 5};

    // when
    std::vector<int32_t> recvList;
    recvList.reserve(dataList.size());

    auto runnable = TestRunnable();
    auto future = runnable.run();
    const auto running = runnable.status();
    for(auto i : dataList) {
        auto notify_future = runnable.notify(i);
        recvList.push_back(notify_future.get());
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    runnable.stop();
    future.wait();
    const auto stopped = runnable.status();

    // then
    ASSERT_EQ(runnable._last, 5);
    ASSERT_TRUE(running);
    ASSERT_FALSE(stopped);
    for(size_t i = 0; i < dataList.size(); ++i) {
        ASSERT_EQ(dataList[i], recvList[i]);
    }
}

TEST(test_ActiveRunnable, run_with_data_type)
{
    // given
    class TestRunnable : public ActiveRunnable<int32_t, void>
    {
    public:
        uint8_t _last = 0;

    private:
        auto __work(int32_t&& data) -> void override
        {
            _last = static_cast<uint8_t>(data);
        }
    };

    const std::vector<int32_t> dataList = {0, 1, 2, 3, 4, 5};

    // when
    auto runnable = TestRunnable();
    auto future = runnable.run();
    const auto running = runnable.status();
    for(auto i : dataList) {
        auto notify_future = runnable.notify(i);
        notify_future.wait();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    runnable.stop();
    future.wait();
    const auto stopped = runnable.status();

    // then
    ASSERT_EQ(runnable._last, 5);
    ASSERT_TRUE(running);
    ASSERT_FALSE(stopped);
}

TEST(test_ActiveRunnable, run_with_return_type)
{
    // given
    class TestRunnable : public ActiveRunnable<void, int32_t>
    {
    public:
        uint8_t _count = 0;

    private:
        auto __work() -> int32_t override
        {
            return _count++;
        }
    };

    constexpr size_t iteration = 5;

    // when
    std::vector<int32_t> recvList;
    recvList.reserve(iteration);

    auto runnable = TestRunnable();
    auto future = runnable.run();
    const auto running = runnable.status();
    for(size_t i = 0; i < iteration; ++i) {
        auto notify_future = runnable.notify();
        recvList.push_back(notify_future.get());
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    runnable.stop();
    future.wait();
    const auto stopped = runnable.status();

    // then
    ASSERT_EQ(runnable._count, iteration);
    ASSERT_TRUE(running);
    ASSERT_FALSE(stopped);
    for(size_t i = 0; i < iteration; ++i) {
        ASSERT_EQ(i, recvList[i]);
    }
}

TEST(test_ActiveRunnable, run_with_void)
{
    // given
    class TestRunnable : public ActiveRunnable<void, void>
    {
    public:
        uint8_t _count = 0;

    private:
        auto __work() -> void override
        {
            ++_count;
        }
    };

    constexpr size_t iteration = 5;

    // when
    auto runnable = TestRunnable();
    auto future = runnable.run();
    const auto running = runnable.status();
    for(size_t i = 0; i < iteration; ++i) {
        auto notify_future = runnable.notify();
        notify_future.wait();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    runnable.stop();
    future.wait();
    const auto stopped = runnable.status();

    // then
    ASSERT_EQ(runnable._count, iteration);
    ASSERT_TRUE(running);
    ASSERT_FALSE(stopped);
}

TEST(test_ActiveRunnable, run_dataType)
{
    // given
    class TestRunnable : public ActiveRunnable<std::tuple<uint8_t, int8_t>, void>
    {
    public:
        std::tuple<uint8_t, int8_t> _last;

    private:
        auto __work(std::tuple<uint8_t, int8_t>&& data) -> void override
        {
            _last = std::move(data);
        }
    };

    auto runnable = TestRunnable();
    std::vector<std::tuple<uint8_t, int8_t>> dataList = {{0, 0}, {1, -1}, {2, -2}, {3, -3}, {4, -4}, {5, -5}};

    // when
    auto future = runnable.run();
    for(auto i : dataList) {
        runnable.notify(i);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    runnable.stop();
    future.wait();

    // then
    ASSERT_EQ(std::get<0>(runnable._last), 5);
    ASSERT_EQ(std::get<1>(runnable._last), -5);
}

TEST(test_ActiveRunnable, already_running)
{
    // given
    class TestRunnable : public ActiveRunnable<int32_t, void>
    {
    public:
        int32_t _last = -1;

    private:
        auto __work(int32_t&& data) -> void override
        {
            _last = data;
        }
    };

    auto runnable = TestRunnable();
    bool exceptionRised = false;
    std::vector<int32_t> dataList = {0, 1, 2, 3, 4, 5};

    // when
    auto future = runnable.run();
    try {
        runnable.run();
    }
    catch(const AlreadyRunningException&) {
        exceptionRised = true;
    }
    for(auto i : dataList) {
        runnable.notify(i);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    runnable.stop();
    future.wait();

    // then
    ASSERT_EQ(runnable._last, 5);
    ASSERT_TRUE(exceptionRised);
}

// set_name()/set_priority() racing run() used to dereference _t after
// _running was set but before _t was assigned. Hammer both while run()
// starts; under TSan the old code reports the race, here we assert the
// final cached values are consistent and nothing crashes.
TEST(test_Runnable, set_name_priority_concurrent_with_run)
{
    class TestRunnable : public Runnable
    {
    private:
        auto __work() -> void override
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    };

    TestRunnable runnable;
    std::atomic<bool> go{false};
    std::vector<std::thread> callers;
    for(int i = 0; i < 4; ++i) {
        callers.emplace_back([&runnable, &go, i]() {
            while(!go.load())
                std::this_thread::yield();
            for(int n = 0; n < 200; ++n) {
                runnable.set_name("race_" + std::to_string(i));
#if defined(WIN32)
                runnable.set_priority(Thread::Policies::DEFAULT);
#elif defined(LINUX)
                runnable.set_priority({Thread::Policies::DEFAULT, Thread::Level::DEFAULT});
#endif
                (void)runnable.get_priority();
            }
        });
    }
    go.store(true);
    auto future = runnable.run();
    for(auto& caller : callers)
        caller.join();

    runnable.set_name("race_final");
    EXPECT_EQ(runnable.get_name(), "race_final");
    runnable.stop();
    future.wait();
}

TEST(test_ActiveRunnable, set_name_priority_concurrent_with_run)
{
    class TestRunnable : public ActiveRunnable<void, void>
    {
    private:
        auto __work() -> void override {}
    };

    TestRunnable runnable;
    std::atomic<bool> go{false};
    std::vector<std::thread> callers;
    for(int i = 0; i < 4; ++i) {
        callers.emplace_back([&runnable, &go, i]() {
            while(!go.load())
                std::this_thread::yield();
            for(int n = 0; n < 200; ++n) {
                runnable.set_name("race_" + std::to_string(i));
#if defined(WIN32)
                runnable.set_priority(Thread::Policies::DEFAULT);
#elif defined(LINUX)
                runnable.set_priority({Thread::Policies::DEFAULT, Thread::Level::DEFAULT});
#endif
                (void)runnable.get_priority();
            }
        });
    }
    go.store(true);
    auto future = runnable.run();
    for(auto& caller : callers)
        caller.join();

    runnable.set_name("race_final");
    EXPECT_EQ(runnable.get_name(), "race_final");
    runnable.stop();
    future.wait();
}
} // namespace common::threading::test
