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

#include "common/threading/Timer.hpp"
#include "common/threading/Thread.hpp"
#include "common/Exception.hpp"
#include "common/Singleton.hpp"

#include "common/Logger.hpp"

#include <algorithm>
#include <thread>
#include <exception>
#include <memory>
#include <mutex>
#include <vector>

#if defined(LINUX)
    #include <unistd.h>
    #include <sys/syscall.h>
#endif

namespace common::threading
{
namespace detail
{
namespace
{
auto current_native_tid() noexcept -> uint64_t
{
#if defined(WIN32)
    return static_cast<uint64_t>(GetCurrentThreadId());
#elif defined(LINUX)
    return static_cast<uint64_t>(::syscall(SYS_gettid));
#else
    return 0;
#endif
}
} // namespace

class TimerDetail final : public Timer, public std::enable_shared_from_this<TimerDetail>
{
private:
    Function _func;
    const Interval _interval;
    const bool _async;
    std::atomic<bool> _running{false};
    std::shared_ptr<Thread> _thread;
    std::future<void> _future;
    std::condition_variable _cv;
    std::mutex _lock;

public:
    TimerDetail(Function&& func, Interval interval, bool async = false) noexcept;
    ~TimerDetail() noexcept;

public:
    auto start() -> std::future<void> override;
    auto stop() noexcept -> void override;
    auto status() noexcept -> bool override;
    auto wait_until_stop() -> void;

private:
    auto is_worker_thread() const noexcept -> bool;
};

class TimerManager : public Singleton<TimerManager>
{
private:
    std::mutex _lock;
    std::vector<std::weak_ptr<TimerDetail>> _timers;
    std::atomic<bool> _shutingdown{false};

public:
    ~TimerManager() noexcept
    {
        // Static destruction must not wait for or join timer workers. The registry
        // holds only weak_ptr observers, so clearing it never destroys a TimerDetail
        // that is still owned by a running timer.
        std::lock_guard<std::mutex> scopedLock(_lock);
        _timers.clear();
    }

    auto regist(std::shared_ptr<TimerDetail> timer) -> void
    {
        if(_shutingdown.load()) {
            return;
        }

        std::lock_guard<std::mutex> scopedLock(_lock);
        _timers.erase(std::remove_if(_timers.begin(), _timers.end(),
                          [](const std::weak_ptr<TimerDetail>& t) { return t.expired(); }),
            _timers.end());
        _timers.push_back(timer);
    }

    auto unregist(const TimerDetail* identity) -> void
    {
        if(nullptr == identity) {
            return;
        }

        // Compare control blocks through weak_from_this() instead of locking the
        // observer: no strong reference is created, so a worker never becomes the
        // last owner of its own TimerDetail.
        const std::weak_ptr<const TimerDetail> target = identity->weak_from_this();
        std::lock_guard<std::mutex> scopedLock(_lock);
        _timers.erase(std::remove_if(_timers.begin(), _timers.end(),
                          [&target](const std::weak_ptr<TimerDetail>& t) {
                              if(t.expired()) {
                                  return true;
                              }
                              return !t.owner_before(target) && !target.owner_before(t);
                          }),
            _timers.end());
    }

    auto force_stop_all() -> void
    {
        _shutingdown.store(true);

        std::vector<std::shared_ptr<TimerDetail>> active;
        {
            std::lock_guard<std::mutex> scopedLock(_lock);
            for(const auto& timer : _timers) {
                if(auto locked = timer.lock()) {
                    active.push_back(std::move(locked));
                }
            }
            _timers.clear();
        }

        // Stop outside the lock: a worker calls unregist() before it sets its
        // promise, so waiting while holding the registry lock would deadlock.
        for(auto& timer : active) {
            timer->stop();
            timer->wait_until_stop();
        }
    }
};

TimerDetail::TimerDetail(Function&& func, Interval interval, bool async /* = false */) noexcept
        : _func(func), _interval(interval), _async(async)
{}

TimerDetail::~TimerDetail() noexcept
{
    stop();

    // An async timer has no user handle: its last owner is the worker lambda, so
    // this destructor can run on the worker thread itself. Never wait for or join
    // the calling worker in that case.
    if(is_worker_thread()) {
        return;
    }

    wait_until_stop();
    if(_thread && !_async) {
        _thread->join();
    }
}

auto TimerDetail::is_worker_thread() const noexcept -> bool
{
    if(!_thread) {
        return false;
    }
    const uint64_t tid = _thread->get_tid();
    return 0 != tid && tid == current_native_tid();
}

auto TimerDetail::start() -> std::future<void>
{
    if(_running.load())
        throw AlreadyRunningException();
    _running.store(true);

    std::shared_ptr<std::promise<void>> timerPromise = std::make_shared<std::promise<void>>();
    std::future<void> timerFuture = timerPromise->get_future();

    // Capture the manager handle at start time so the worker never calls the
    // static accessor again while shutting down. An async timer has no user
    // handle, so the worker lambda also keeps the TimerDetail alive and releases
    // it after the thread promise has been signalled (see ~TimerDetail guard).
    auto manager = TimerManager::get_instance();
    std::shared_ptr<TimerDetail> self;
    if(_async) {
        self = shared_from_this();
    }

    _thread = Thread::create();
    _future = _thread->start([this, timerPromise, manager, self]() {
        {
            std::unique_lock<std::mutex> lock(_lock);
            _cv.wait_for(lock, _interval, [this]() { return !_running.load(); });
        }

        while(_running.load()) {
            if(false == _func()) {
                break;
            }

            std::unique_lock<std::mutex> lock(_lock);
            _cv.wait_for(lock, _interval, [this]() { return !_running.load(); });
        }
        manager->unregist(this);
        timerPromise->set_value();
    });
    if(_async) {
        _thread->detach();
    }
    return timerFuture;
}

auto TimerDetail::stop() noexcept -> void
{
    _running.store(false);
    _cv.notify_all();
}

auto TimerDetail::status() noexcept -> bool
{
    return _running.load();
}

auto TimerDetail::wait_until_stop() -> void
{
    if(_future.valid()) {
        _future.wait();
    }
}
} // namespace detail

auto Timer::__create(Function&& func, Interval interval) noexcept -> std::unique_ptr<Timer, std::function<void(Timer*)>>
{
    auto sharedTimer = std::make_shared<detail::TimerDetail>(std::forward<Function>(func), interval);
    detail::TimerManager::get_instance()->regist(sharedTimer);
    return std::unique_ptr<Timer, std::function<void(Timer*)>>(
        sharedTimer.get(), [sharedTimer](Timer*) mutable { sharedTimer.reset(); });
}

// Suppression baseline (COMMO-98): the tracked AlreadyRunningException path of start() is
// unreachable for a fresh TimerDetail (_running == false); only resource exhaustion (e.g. thread
// creation failure) remains, which terminates under the noexcept contract.
// Release condition: remove when the noexcept contract of Timer::async is revisited.
// NOLINTNEXTLINE(bugprone-exception-escape): AlreadyRunning unreachable (fresh TimerDetail); OOM terminates
auto Timer::async(Function&& func, Interval interval) noexcept -> std::future<void>
{
    auto sharedTimer = std::make_shared<detail::TimerDetail>(std::forward<Function>(func), interval, true);
    detail::TimerManager::get_instance()->regist(sharedTimer);
    return sharedTimer->start();
}
} // namespace common::threading