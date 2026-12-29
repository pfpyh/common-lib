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

#include "common/threading/Timer.hpp"
#include "common/Logger.hpp"

#include <array>
#include <atomic>
#include <chrono>
#include <future>
#include <thread>
#include <vector>

namespace common::threading::test
{
namespace
{
template <typename Predicate>
auto wait_until(Predicate predicate, std::chrono::milliseconds timeout) -> bool
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while(!predicate()) {
        if(std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::yield();
    }
    return true;
}
} // namespace

TEST(test_Timer, start)
{
    // given
    uint8_t count = 0;
    auto timer = Timer::create(
        [&count]() -> bool {
            ++count;
            if(count == 10)
                return false;
            return true;
        },
        std::chrono::milliseconds(10));

    // when
    auto future = timer->start();
    future.wait();

    // then
    ASSERT_EQ(count, 10);
}

TEST(test_Timer, stop)
{
    // given
    uint8_t count = 0;
    auto timer = Timer::create(
        [&count]() -> bool {
            ++count;
            if(count == 255)
                return false;
            return true;
        },
        std::chrono::milliseconds(10));

    // when
    auto future = timer->start();
    timer->stop();
    future.wait();

    // then
    ASSERT_NE(count, 255);
}

TEST(test_Timer, async_start)
{
    // given
    std::atomic<bool> isRunning = true;
    bool result = false;
    std::shared_ptr<std::future<void>> future;
    {
        future = std::make_shared<std::future<void>>(Timer::async(
            [&isRunning, &result]() -> bool {
                if(!isRunning.load()) {
                    result = true;
                    return false;
                }
                return true;
            },
            std::chrono::milliseconds(10)));
    }

    // when
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    isRunning.store(false);
    future->wait();

    // then
    ASSERT_TRUE(result);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
}

TEST(test_Timer, stop_is_repeatable)
{
    // given
    std::atomic<uint8_t> count{0};
    auto timer = Timer::create(
        [&count]() -> bool {
            ++count;
            return true;
        },
        std::chrono::milliseconds(1));

    // when: stop before start and repeated stops must be harmless
    timer->stop();
    timer->stop();

    auto future = timer->start();
    ASSERT_TRUE(wait_until([&count]() { return count.load() > 0; }, std::chrono::milliseconds(2000)));

    timer->stop();
    timer->stop();

    // then
    ASSERT_EQ(future.wait_for(std::chrono::seconds(2)), std::future_status::ready);
}

TEST(test_Timer, destroy_handle_stops_and_joins_worker)
{
    // given
    std::atomic<uint32_t> count{0};
    {
        auto timer = Timer::create(
            [&count]() -> bool {
                ++count;
                return true;
            },
            std::chrono::milliseconds(1));
        auto future = timer->start();
        ASSERT_TRUE(wait_until([&count]() { return count.load() > 0; }, std::chrono::milliseconds(2000)));
        // handle is destroyed here without an explicit stop()
    }

    // then: the destructor stops and joins the worker, so no more ticks arrive
    const uint32_t afterDestroy = count.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    ASSERT_EQ(count.load(), afterDestroy);
}

TEST(test_Timer, start_stop_repeated_cycles)
{
    constexpr int32_t iterations = 100;
    for(int32_t i = 0; i < iterations; ++i) {
        std::atomic<int32_t> count{0};
        auto timer = Timer::create(
            [&count]() -> bool {
                ++count;
                return true;
            },
            std::chrono::microseconds(200));
        auto future = timer->start();
        if(i % 2 == 0) {
            timer->stop();
        }
        else {
            ASSERT_TRUE(wait_until([&count]() { return count.load() > 0; }, std::chrono::milliseconds(2000)));
            timer->stop();
        }
        ASSERT_EQ(future.wait_for(std::chrono::seconds(2)), std::future_status::ready);
    }
}

TEST(test_Timer, regist_unregist_parallel)
{
    constexpr int32_t workerCount = 4;
    static constexpr int32_t iterationsPerWorker = 20;
    std::atomic<int32_t> failures{0};
    std::vector<std::thread> threads;
    threads.reserve(workerCount);

    for(int32_t w = 0; w < workerCount; ++w) {
        threads.emplace_back([&failures, w]() {
            for(int32_t i = 0; i < iterationsPerWorker; ++i) {
                std::atomic<int32_t> count{0};
                auto timer = Timer::create(
                    [&count]() -> bool {
                        ++count;
                        return true;
                    },
                    std::chrono::microseconds(100));
                auto future = timer->start();
                if((w + i) % 2 == 0) {
                    timer->stop();
                }
                else {
                    (void)wait_until([&count]() { return count.load() > 0; }, std::chrono::milliseconds(2000));
                    timer->stop();
                }
                if(future.wait_for(std::chrono::seconds(2)) != std::future_status::ready) {
                    ++failures;
                }
            }
        });
    }

    for(auto& thread : threads) {
        thread.join();
    }
    ASSERT_EQ(failures.load(), 0);
}

TEST(test_Timer, created_without_start_can_be_destroyed)
{
    for(int32_t i = 0; i < 20; ++i) {
        auto timer = Timer::create([]() -> bool { return false; }, std::chrono::milliseconds(1));
        ASSERT_NE(timer, nullptr);
    }

    auto timer = Timer::create([]() -> bool { return false; }, std::chrono::milliseconds(1));
    auto future = timer->start();
    ASSERT_EQ(future.wait_for(std::chrono::seconds(2)), std::future_status::ready);
}

TEST(test_Timer, async_timers_complete_repeatedly)
{
    constexpr int32_t rounds = 3;
    constexpr int32_t timerCount = 8;
    static constexpr int32_t expectedTicks = 2;

    for(int32_t round = 0; round < rounds; ++round) {
        std::array<std::atomic<int32_t>, timerCount> counts;
        for(auto& count : counts) {
            count.store(0);
        }

        std::vector<std::future<void>> futures;
        futures.reserve(timerCount);
        for(int32_t i = 0; i < timerCount; ++i) {
            futures.push_back(Timer::async(
                [&counts, i]() -> bool { return ++counts[i] < expectedTicks; }, std::chrono::microseconds(200)));
        }

        for(auto& future : futures) {
            ASSERT_EQ(future.wait_for(std::chrono::seconds(5)), std::future_status::ready);
        }
        for(int32_t i = 0; i < timerCount; ++i) {
            ASSERT_EQ(counts[i].load(), expectedTicks);
        }
        // Let each detached worker release its own last reference.
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}
} // namespace common::threading::test