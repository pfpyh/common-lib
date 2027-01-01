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

#pragma once

#include <deque>
#include <memory>
#include <thread>
#include <future>

#include <iostream>

namespace common
{
/**
 * @class WorkQueue
 * @brief A thread-safe work queue for task management in thread pools
 * 
 * WorkQueue provides a thread-safe container for storing and managing tasks
 * that can be executed by worker threads. It supports both FIFO task retrieval
 * and work-stealing from the back of the queue for load balancing.
 *
 * Closing semantics (COMMO-100): finalize() closes the queue permanently and
 * wakes every pop() waiter. A closed queue rejects new pushes: the task is not
 * enqueued, is never executed, and the returned future becomes ready with
 * std::future_errc::broken_promise. Tasks already queued are still returned by
 * pop() (drain); pop() returns nullptr only when no task remains.
 *
 * Leftover cleanup (COMMO-101): clear() discards tasks that are still queued
 * without executing them, so their futures become ready with
 * std::future_errc::broken_promise. It is kept separate from finalize() so the
 * drain behaviour of a closed queue is preserved. TaskExecutor::stop() calls
 * clear() after all workers have been joined.
 */
class WorkQueue
{
private:
    std::deque<std::function<void()>> _tasks;
    mutable std::mutex _lock;
    std::condition_variable _cv;
    bool _closed = false; // Guarded by _lock. Set once by finalize(); read by push() and pop().

public:
    /**
     * @brief Adds a task to the work queue
     * @tparam ReturnType The return type of the task function
     * @param task The task function to be executed
     * @return A future object that can be used to retrieve the task result
     * 
     * Wraps the task in a packaged_task and adds it to the queue. The task
     * will be executed asynchronously by a worker thread. Returns a future
     * that can be used to wait for completion and retrieve the result.
     *
     * After finalize() the task is not enqueued and never runs. The packaged_task
     * is destroyed inside push(), so the returned future is already ready with
     * std::future_errc::broken_promise. noexcept is kept in both cases.
     */
    template <typename ReturnType>
    auto push(std::function<ReturnType()>&& task) noexcept -> std::future<ReturnType>
    {
        using TaskType = std::packaged_task<ReturnType()>;

        auto packagedTask = std::make_shared<TaskType>(std::move(task));
        std::future<ReturnType> future = packagedTask->get_future();
        bool enqueued = false;
        {
            std::lock_guard<std::mutex> lock(_lock);
            if(!_closed) {
                _tasks.emplace_back([task = std::move(packagedTask)]() { (*task)(); });
                enqueued = true;
            }
        }

        if(enqueued) {
            _cv.notify_one();
        }
        return future;
    }

    /**
     * @brief Retrieves and removes a task from the front of the queue
     * @param running Reference to atomic boolean indicating if the system is running
     * @return A task function to execute, or nullptr if the queue is empty and system is stopping
     * 
     * Blocks until a task is available, the system stops running, or the queue is
     * closed with finalize(). Uses condition variable to efficiently wait for new tasks.
     * Returns the first task in FIFO order.
     *
     * Condition precedence: a queued task wins. If _tasks is not empty the front task
     * is returned even when _closed is set or running is false (drain attempt, as before).
     * nullptr is returned only when _tasks is empty; after finalize() that exit is
     * immediate and no longer depends on running, because _closed is part of the wait
     * predicate and is set under _lock (this closes the lost-wakeup window between the
     * predicate check and entering the wait).
     *
     * Note (COMMO-101): running is only a wait predicate. Changing it to false alone does
     * not wake a thread already blocked in pop() (there is no notify), so finalize() is
     * the canonical wake-up path for shutdown; a new push() also wakes one waiter.
     */
    auto pop(const std::atomic<bool>& running) -> std::function<void()>
    {
        std::unique_lock<std::mutex> lock(_lock);
        _cv.wait(lock, [this, &running]() { return _closed || !_tasks.empty() || !running.load(); });

        if(_tasks.empty()) {
            return nullptr;
        }

        auto task = std::move(_tasks.front());
        _tasks.pop_front();
        return task;
    }

    /**
     * @brief Checks if the work queue is empty
     * @return True if the queue contains no tasks, false otherwise
     * 
     * Thread-safe method to check if the queue is empty. Uses a lock guard
     * to ensure atomic read of the queue state.
     */
    auto empty() const -> bool
    {
        std::lock_guard<std::mutex> lock(_lock);
        return _tasks.empty();
    }

    /**
     * @brief Attempts to steal a task from the back of the queue
     * @return A task function to execute, or nullptr if unsuccessful
     * 
     * Non-blocking operation that attempts to acquire the lock and steal
     * a task from the back of the queue. Used for work-stealing load balancing.
     * Returns nullptr if lock cannot be acquired or queue is empty.
     */
    auto try_steal() -> std::function<void()>
    {
        std::unique_lock<std::mutex> lock(_lock, std::try_to_lock);
        if(!lock.owns_lock() || _tasks.empty()) {
            return nullptr;
        }

        auto task = std::move(_tasks.back());
        _tasks.pop_back();
        return task;
    }

    /**
     * @brief Returns the number of tasks currently in the queue
     * @return The size of the task queue
     * 
     * Thread-safe method to get the current number of pending tasks.
     * Uses a lock guard to ensure atomic read of the queue size.
     */
    auto size() const -> size_t
    {
        std::lock_guard<std::mutex> lock(_lock);
        return _tasks.size();
    }

    /**
     * @brief Closes the queue and notifies all waiting threads to wake up
     * 
     * Sets the lock-protected closed flag, then notifies all threads waiting on the
     * condition variable. Because the flag is changed under the same lock the wait
     * predicate uses, a wake-up cannot be lost between checking the predicate and
     * blocking. Used during shutdown to wake up all threads so they can check the
     * running/closed state and exit gracefully. Idempotent: repeated calls are safe.
     */
    auto finalize() -> void
    {
        {
            std::lock_guard<std::mutex> lock(_lock);
            _closed = true;
        }
        _cv.notify_all();
    }

    /**
     * @brief Discards every task currently queued without executing it
     *
     * Drops all tasks waiting in the queue. A dropped task never runs, and destroying its
     * packaged_task makes the associated future ready with std::future_errc::broken_promise.
     * Thread-safe and idempotent: an empty queue is left unchanged. clear() does not reopen
     * the queue or change the closed state, so a closed queue stays closed and push() keeps
     * rejecting new tasks with broken_promise.
     *
     * Intended for shutdown cleanup after the consumers of the queue have stopped, for
     * example TaskExecutor::stop(), which calls clear() once all worker threads are joined
     * so no worker can take a task at the same time. Clearing a queue that still has active
     * consumers is safe but drops tasks they have not popped yet.
     */
    auto clear() -> void
    {
        std::deque<std::function<void()>> discarded;
        {
            std::lock_guard<std::mutex> lock(_lock);
            discarded.swap(_tasks);
        }
        // discarded is destroyed here, outside _lock: breaking the promises may run user
        // code (captured object destructors), which must not happen while holding the lock.
    }
};
} // namespace common