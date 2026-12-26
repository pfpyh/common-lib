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
#include <vector>

#if defined(LINUX)
    #include <fstream>
    #include <string>
#endif

#include "common/threading/Thread.hpp"
#include "common/Exception.hpp"

namespace common::threading::test
{
#if defined(LINUX)
namespace
{
// Native thread name as the kernel sees it, not the cached get_name() value.
auto read_native_name(uint64_t tid) -> std::string
{
    std::ifstream comm("/proc/self/task/" + std::to_string(tid) + "/comm");
    std::string name;
    std::getline(comm, name);
    return name;
}
} // namespace
#endif

TEST(test_Thread, create)
{
    // given
    bool value = false;
    auto t = Thread::create();

    // when
    auto future = t->start([&value]() { value = true; });
    t->detach();
    future.wait();

    // then
    ASSERT_TRUE(value);
}

TEST(test_Thread, start_already_running)
{
    // given
    std::atomic<bool> running{true};
    auto t = Thread::create();
    auto future = t->start([&running]() {
        while(running.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
    });

    // when & then
    bool catched = false;
    try {
        t->start([&running]() {});
    }
    catch([[maybe_unused]] AlreadyRunningException& e) {
        catched = true;
    }
    ASSERT_TRUE(catched);

    running.store(false);
    future.wait();

    catched = false;
    running.store(true);
    try {
        auto future_ = t->start([&running]() {
            while(running.load())
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
        });

        running.store(false);
        future_.wait();
    }
    catch([[maybe_unused]] AlreadyRunningException& e) {
        catched = true;
    }
    ASSERT_FALSE(catched);
}

TEST(test_Thread, start_already_running_detached)
{
    // given
    std::atomic<bool> running{true};
    auto t = Thread::create();
    auto future = t->start([&running]() {
        while(running.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
    });
    t->detach();

    // when & then
    bool catched = false;
    try {
        t->start([&running]() {});
    }
    catch([[maybe_unused]] AlreadyRunningException& e) {
        catched = true;
    }
    ASSERT_TRUE(catched);

    running.store(false);
    future.wait();

    catched = false;
    running.store(true);
    try {
        auto future_ = t->start([&running]() {
            while(running.load())
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
        });
        t->detach();

        running.store(false);
        future_.wait();
    }
    catch([[maybe_unused]] AlreadyRunningException& e) {
        catched = true;
    }
    ASSERT_FALSE(catched);
}

TEST(test_Thread, set_name_priority_before_start)
{
    // given
    std::atomic<bool> running{true};
    auto t = Thread::create();

    // when
    const std::string testThreadName{"unit_test_t"};
    t->set_name(testThreadName);

#if defined(WIN32)
    const Thread::Priority testThreadPrio = Thread::Policies::TIME_CRITICAL;
#elif defined(LINUX)
    const Thread::Priority testThreadPrio = {Thread::Policies::RR, 15};
#endif
    ASSERT_TRUE(t->set_priority(testThreadPrio));

    auto future = t->start([&running]() {
        while(running.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
    });

    const auto threadName = t->get_name();
    const auto threadPrio = t->get_priority();

    running.store(false);
    future.wait();

    // then
    ASSERT_TRUE(threadName == testThreadName);
    ASSERT_TRUE(threadPrio == testThreadPrio);
}

TEST(test_Thread, set_name_priority_after_start)
{
    // given
    std::atomic<bool> running{true};
    auto t = Thread::create();

    // when
    const std::string testThreadName{"unit_test_t"};

#if defined(WIN32)
    const Thread::Priority testThreadPrio = Thread::Policies::TIME_CRITICAL;
#elif defined(LINUX)
    const Thread::Priority testThreadPrio = {Thread::Policies::OTHER, 0};
#endif
    ASSERT_TRUE(t->set_priority(testThreadPrio));

    auto future = t->start([&running]() {
        while(running.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
    });

    t->set_name(testThreadName);
    t->set_priority(testThreadPrio);

    const auto threadName = t->get_name();
    const auto threadPrio = t->get_priority();

    running.store(false);
    future.wait();

    // then
    ASSERT_TRUE(threadName == testThreadName);
    ASSERT_TRUE(threadPrio == testThreadPrio);
}

#if defined(LINUX)
TEST(test_Thread, native_name_applied_before_and_after_start)
{
    // given
    std::atomic<bool> running{true};
    auto t = Thread::create();
    t->set_name("cl_native_1");

    // when
    auto future = t->start([&running]() {
        while(running.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
    });

    // then: name set before start is applied to the native thread
    ASSERT_NE(t->get_tid(), 0u);
    EXPECT_EQ(read_native_name(t->get_tid()), "cl_native_1");

    // when: renamed while running
    t->set_name("cl_native_2");

    // then
    EXPECT_EQ(read_native_name(t->get_tid()), "cl_native_2");

    running.store(false);
    future.wait();
}

TEST(test_Thread, native_name_truncated_to_15_chars_on_linux)
{
    // given: longer than the 15-char Linux native name limit
    std::atomic<bool> running{true};
    auto t = Thread::create();
    t->set_name("cl_native_long_name");

    // when
    auto future = t->start([&running]() {
        while(running.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
    });

    // then: native name is truncated, cached name keeps the full request
    EXPECT_EQ(read_native_name(t->get_tid()), "cl_native_long_");
    EXPECT_EQ(t->get_name(), "cl_native_long_name");

    // when: renamed while running to another over-long name
    t->set_name("cl_native_long_name2");

    // then
    EXPECT_EQ(read_native_name(t->get_tid()), "cl_native_long_");

    running.store(false);
    future.wait();
}

TEST(test_Thread, set_priority_after_start_applies_and_returns_to_default)
{
    // Probe whether this environment allows scheduling-policy changes at
    // all (containers may block them); SCHED_BATCH needs no privilege.
    struct sched_param param{};
    param.sched_priority = 0;
    if(0 != sched_setscheduler(0, SCHED_BATCH, &param))
        GTEST_SKIP() << "scheduling policy change not permitted here";
    ASSERT_EQ(0, sched_setscheduler(0, SCHED_OTHER, &param));

    // given
    std::atomic<bool> running{true};
    auto t = Thread::create();
    auto future = t->start([&running]() {
        while(running.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
    });
    const auto tid = static_cast<pid_t>(t->get_tid());
    ASSERT_NE(tid, 0);

    // when: changed after start, it must target this thread
    EXPECT_TRUE(t->set_priority({Thread::Policies::BATCH, 0}));
    EXPECT_EQ(sched_getscheduler(tid), SCHED_BATCH);

    // when: returned to the default policy (previously a silent no-op)
    EXPECT_TRUE(t->set_priority({Thread::Policies::DEFAULT, Thread::Level::DEFAULT}));
    EXPECT_EQ(sched_getscheduler(tid), SCHED_OTHER);

    // when: an invalid combination fails and keeps the cached priority
    EXPECT_FALSE(t->set_priority({Thread::Policies::OTHER, 15}));
    EXPECT_EQ(t->get_priority(), Thread::Priority({Thread::Policies::DEFAULT, Thread::Level::DEFAULT}));
    EXPECT_EQ(sched_getscheduler(tid), SCHED_OTHER);

    running.store(false);
    future.wait();
}
#endif

TEST(test_Thread, async)
{
    // given
    std::atomic<bool> value{false};

    // when
    auto future = Thread::async([&value]() { value.store(true); });
    future.wait();

    // then
    ASSERT_TRUE(value.load());
}

TEST(test_Thread, set_name_priority_concurrent_with_start)
{
    std::atomic<bool> running{true};
    auto t = Thread::create();
    std::atomic<bool> go{false};
    std::vector<std::thread> callers;
    for(int i = 0; i < 4; ++i) {
        callers.emplace_back([&t, &go, i]() {
            while(!go.load())
                std::this_thread::yield();
            for(int n = 0; n < 200; ++n) {
                t->set_name("race_" + std::to_string(i));
#if defined(WIN32)
                t->set_priority(Thread::Policies::DEFAULT);
#elif defined(LINUX)
                t->set_priority({Thread::Policies::DEFAULT, Thread::Level::DEFAULT});
#endif
                (void)t->get_priority();
                (void)t->get_tid();
            }
        });
    }
    go.store(true);
    auto future = t->start([&running]() {
        while(running.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
    });
    for(auto& caller : callers)
        caller.join();

    t->set_name("race_final");
    EXPECT_EQ(t->get_name(), "race_final");
#if defined(LINUX)
    EXPECT_EQ(read_native_name(t->get_tid()), "race_final");
#endif
    running.store(false);
    future.wait();
}
} // namespace common::threading::test
