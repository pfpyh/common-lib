#include "common/container/WorkQueue.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <future>

namespace common::test
{
TEST(test_WorkQueue, pop_returns_null_after_finalize_while_running)
{
    // given: the queue is already closed before pop() starts, with running still true.
    // This is the state a worker reaches when finalize() lands between its loop check and
    // the wait; before the COMMO-100 fix pop() blocked forever here (lost wake-up).
    WorkQueue queue;
    std::atomic<bool> running{true};
    queue.finalize();

    // when
    auto future = std::async(std::launch::async, [&queue, &running]() { return queue.pop(running); });

    // then
    auto status = future.wait_for(std::chrono::seconds(2));
    if(status != std::future_status::ready) {
        // Unblock a stuck pop() so the async thread can finish and the test fails cleanly
        // instead of hanging the test binary.
        running.store(false);
        queue.finalize();
    }
    ASSERT_EQ(status, std::future_status::ready);
    auto task = future.get();
    EXPECT_FALSE(static_cast<bool>(task));
}

TEST(test_WorkQueue, finalize_is_idempotent)
{
    // given
    WorkQueue queue;
    std::atomic<bool> running{true};

    // when: finalize() may be called repeatedly (for example by repeated stop()).
    queue.finalize();
    queue.finalize();
    queue.finalize();

    // then
    auto future = std::async(std::launch::async, [&queue, &running]() { return queue.pop(running); });
    ASSERT_EQ(future.wait_for(std::chrono::seconds(2)), std::future_status::ready);
    auto task = future.get();
    EXPECT_FALSE(static_cast<bool>(task));
}

TEST(test_WorkQueue, pop_drains_tasks_queued_before_finalize)
{
    // given
    WorkQueue queue;
    std::atomic<bool> running{true};
    auto result = queue.push<int>([]() { return 42; });

    // when
    queue.finalize();
    queue.finalize();

    // then: drain is preserved — tasks queued before close are still returned even though
    // the queue is closed and running is true.
    auto task = queue.pop(running);
    ASSERT_TRUE(static_cast<bool>(task));
    task();
    ASSERT_EQ(result.wait_for(std::chrono::seconds(1)), std::future_status::ready);
    EXPECT_EQ(result.get(), 42);

    // Once empty, pop() returns nullptr immediately with running still true.
    EXPECT_FALSE(static_cast<bool>(queue.pop(running)));
}

TEST(test_WorkQueue, pop_returns_queued_task_when_running_is_false)
{
    // given
    WorkQueue queue;
    std::atomic<bool> running{true};
    auto result = queue.push<int>([]() { return 7; });

    // when
    running.store(false);

    // then: a queued task still wins over the stop state (drain attempt).
    auto task = queue.pop(running);
    ASSERT_TRUE(static_cast<bool>(task));
    task();
    ASSERT_EQ(result.wait_for(std::chrono::seconds(1)), std::future_status::ready);
    EXPECT_EQ(result.get(), 7);
    EXPECT_FALSE(static_cast<bool>(queue.pop(running)));
}

TEST(test_WorkQueue, push_after_finalize_is_not_enqueued_and_breaks_promise)
{
    // given
    WorkQueue queue;
    std::atomic<bool> running{true};
    std::atomic<bool> executed{false};
    queue.finalize();

    // when: push() after close keeps noexcept and returns a future without enqueuing.
    auto future = queue.push<int>([&executed]() {
        executed.store(true);
        return 1;
    });

    // then: the task never runs and the future is ready with broken_promise.
    EXPECT_EQ(queue.size(), 0u);
    EXPECT_FALSE(static_cast<bool>(queue.pop(running)));
    ASSERT_EQ(future.wait_for(std::chrono::seconds(1)), std::future_status::ready);
    bool brokenPromise = false;
    try {
        (void)future.get();
    }
    catch(const std::future_error& e) {
        brokenPromise = (e.code() == std::make_error_code(std::future_errc::broken_promise));
    }
    EXPECT_TRUE(brokenPromise);
    EXPECT_FALSE(executed.load());
}
} // namespace common::test
