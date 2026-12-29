#include "common/container/WorkQueue.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <future>

namespace common::test
{
namespace
{
auto isBrokenPromise(std::future<int>& future) -> bool
{
    if(future.wait_for(std::chrono::seconds(1)) != std::future_status::ready) {
        return false;
    }
    try {
        (void)future.get();
    }
    catch(const std::future_error& e) {
        return e.code() == std::make_error_code(std::future_errc::broken_promise);
    }
    return false;
}
} // namespace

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

TEST(test_WorkQueue, clear_discards_queued_tasks_and_breaks_promises)
{
    // given: two tasks queued before the queue is closed
    WorkQueue queue;
    std::atomic<bool> running{true};
    std::atomic<bool> executed{false};
    auto first = queue.push<int>([&executed]() {
        executed.store(true);
        return 1;
    });
    auto second = queue.push<int>([&executed]() {
        executed.store(true);
        return 2;
    });
    queue.finalize();

    // when: clear() discards the tasks that were still queued at close.
    queue.clear();
    queue.clear(); // idempotent

    // then: the queue is empty, pop() returns nullptr, and both futures are ready with
    // broken_promise because the destroyed packaged_tasks can no longer set a value.
    EXPECT_EQ(queue.size(), 0u);
    EXPECT_FALSE(static_cast<bool>(queue.pop(running)));
    EXPECT_TRUE(isBrokenPromise(first));
    EXPECT_TRUE(isBrokenPromise(second));
    EXPECT_FALSE(executed.load());

    // clear() does not reopen the queue: pushes are still rejected after it.
    auto late = queue.push<int>([]() { return 3; });
    EXPECT_TRUE(isBrokenPromise(late));
}

TEST(test_WorkQueue, clear_on_open_queue_drops_pending_tasks_and_keeps_queue_usable)
{
    // given
    WorkQueue queue;
    std::atomic<bool> running{true};
    std::atomic<bool> executed{false};
    auto pending = queue.push<int>([&executed]() {
        executed.store(true);
        return 4;
    });

    // when: clear() drops the queued task even though the queue is not closed.
    queue.clear();

    // then: the dropped task never runs and its future is broken, while the open queue
    // still accepts and returns new tasks.
    EXPECT_EQ(queue.size(), 0u);
    EXPECT_TRUE(isBrokenPromise(pending));
    EXPECT_FALSE(executed.load());

    auto next = queue.push<int>([]() { return 5; });
    auto task = queue.pop(running);
    ASSERT_TRUE(static_cast<bool>(task));
    task();
    ASSERT_EQ(next.wait_for(std::chrono::seconds(1)), std::future_status::ready);
    EXPECT_EQ(next.get(), 5);
}
} // namespace common::test
