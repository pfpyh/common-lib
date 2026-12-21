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

#include "common/threading/Thread.hpp"
#include "common/lifecycle/Application.h"
#include "common/lifecycle/Resource.hpp"
#include "common/Logger.hpp"
#include "common/Exception.hpp"

#include <thread>
#include <functional>
#include <memory>

#if defined(LINUX)
#include <unistd.h>
#include <sys/syscall.h>
#endif

namespace common::threading
{
namespace detail
{
class ThreadDetail final : public Thread
                         , public std::enable_shared_from_this<ThreadDetail>
{
private :
    std::shared_ptr<std::thread> _thread;
    std::shared_ptr<std::promise<void>> _promise;

#if defined(WIN32)
    Priority _priority = Policies::DEFAULT;
#elif defined(LINUX)
    Priority _priority = {Policies::DEFAULT, Level::DEFAULT};
#endif
    std::string _name{lifecycle::get_app_name()};
    uint64_t _tid = 0;
    std::atomic<bool> _started{false};

public :
    ~ThreadDetail() noexcept final = default;

public :
    auto start(std::function<void()>&& func) -> std::future<void> override
    {
        if(_started.load()) 
        {
            LogError << "[" << std::hex << _tid << "][" << _name << "] thread already running";
            throw AlreadyRunningException();
        }

        join();

        _promise = std::make_shared<std::promise<void>>();
        auto future = _promise->get_future();
        auto initPromise = std::make_shared<std::promise<void>>();
        auto initFuture = initPromise->get_future();
        _thread = std::make_shared<std::thread>([this,
                                                 work = std::move(func),
                                                 ip = std::move(initPromise),
                                                 priority = _priority,
                                                 name = _name]() {
#if (STRICT_MODE_ENABLED)
            lifecycle::Resource<Thread> resource;
            resource.track(shared_from_this());
#endif
            _started.store(true);
#if defined(WIN32)
            _tid = static_cast<uint64_t>(GetCurrentThreadId());
#elif defined(LINUX)
            _tid = static_cast<uint64_t>(syscall(SYS_gettid));
#endif
            apply_priority(priority, name);
            apply_name(name);
            ip->set_value();
            work();
            _started.store(false);
#if (STRICT_MODE_ENABLED)
            resource.release();
#endif
            _promise->set_value();
        });
        initFuture.wait();
        return future;
    } 

    auto status() noexcept -> bool override
    {
        return _started.load();
    }

    auto detach() -> void override
    {
        if(!_thread || !_thread->joinable())
        {
            LogError << "[" << std::hex << _tid << "][" << _name << "] can't detach";
            throw BadHandlingException("invalid thread");
        }
        _thread->detach();
    }

    auto join() noexcept -> void override
    {
        if(_thread && _thread->joinable())
            _thread->join();
    }

    auto apply_priority(const Priority& priority, const std::string& name) -> bool
    {
#if defined(WIN32)
        return apply_native_priority(GetCurrentThread(), priority, name);
#elif defined(LINUX)
        return apply_native_priority(pthread_self(), priority, name);
#endif
    }

    // Applies unconditionally, including the default priority, so a thread
    // raised to a real-time policy can be returned to the default. The old
    // code skipped the default, which made that return a silent no-op.
    auto apply_native_priority(std::thread::native_handle_type handle,
                               const Priority& priority,
                               const std::string& name) -> bool
    {
#if defined(WIN32)
        if(false == SetThreadPriority(handle, priority))
        {
            LogWarn << "[" << std::hex << _tid << std::dec << "][" << name << "] failed to set thread priority (" << GetLastError() << ")";
            return false;
        }
#elif defined(LINUX)
        struct sched_param param {};
        param.sched_priority = std::get<1>(priority);
        // pthread_setschedparam takes the pthread_t handle; the old code
        // passed it to sched_setscheduler, whose first argument is a pid.
        // It reports errors through its return value, not errno.
        const int result = pthread_setschedparam(handle, std::get<0>(priority), &param);
        if(0 != result)
        {
            LogWarn << "[" << std::hex << _tid << std::dec << "][" << name << "] failed to set thread priority (" << result << ")";
            return false;
        }
#endif
        return true;
    }

    auto apply_name(const std::string& name) -> void
    {
#if defined(WIN32)
        apply_native_name(GetCurrentThread(), name);
#elif defined(LINUX)
        apply_native_name(pthread_self(), name);
#endif
    }

    // Linux native thread names are limited to 15 characters (+ NUL);
    // pthread_setname_np fails with ERANGE beyond that, so truncate instead
    // of silently leaving the previous name. get_name() keeps the full
    // requested name. Failures are logged, not silently ignored.
    auto apply_native_name(std::thread::native_handle_type handle, const std::string& name) -> void
    {
#if defined(WIN32)
        std::wstring wideName(name.begin(), name.end());
        const HRESULT result = SetThreadDescription(handle, wideName.c_str());
        if(FAILED(result))
        {
            LogWarn << "[" << std::hex << _tid << std::dec << "][" << name << "] failed to set thread name (" << result << ")";
        }
#elif defined(LINUX)
        constexpr size_t maxNativeNameLength = 15;
        const std::string nativeName = name.substr(0, maxNativeNameLength);
        const int result = pthread_setname_np(handle, nativeName.c_str());
        if(0 != result)
        {
            LogWarn << "[" << std::hex << _tid << std::dec << "][" << name << "] failed to set thread name (" << result << ")";
        }
#endif
    }

    auto set_priority(const Priority& priority) -> bool override
    {
        if(_started.load() && !_thread->joinable())
        {
            LogError << "[" << std::hex << _tid << "][" << _name << "] can't set thread priority";
            throw BadHandlingException("invalid thread");
        }
        if(!_started.load())
        {
            _priority = priority;
            return true;
        }
        // Keep the cached priority unchanged when applying fails, so
        // get_priority() does not claim a priority the thread does not have.
        if(!apply_native_priority(_thread->native_handle(), priority, _name)) return false;
        _priority = priority;
        return true;
    }

    auto get_priority() const noexcept -> Priority override
    {
        return _priority;
    }

    auto set_name(const std::string& name) -> void
    {
        if(_started.load() && !_thread->joinable())
        {
            LogError << "[" << std::hex << _tid << "][" << _name << "] can't set thread name (" << name << ")";
            throw BadHandlingException("invalid thread");
        }
        _name = name;
        if(!_started.load()) return;

        apply_native_name(_thread->native_handle(), name);
    }

    auto get_name() const noexcept -> const std::string&
    {
        return _name;
    }

    auto get_tid() const noexcept -> uint64_t override
    {
        return _tid;
    }
};
} // namespace detail

auto Thread::__create() noexcept -> std::shared_ptr<Thread>
{
    auto t = std::shared_ptr<Thread>(new detail::ThreadDetail, [](detail::ThreadDetail* obj){
        obj->join();
        delete obj;
    });

    // lifecycle::ResourceManager::get_instance()->track(std::weak_ptr<Thread>(t));
    return t;
}

auto Thread::async(std::function<void()>&& func) noexcept -> std::future<void>
{
    auto promise = std::make_shared<std::promise<void>>();
    auto future = promise->get_future();
    
    std::thread([promise, work = std::move(func)]() {
        work();
        promise->set_value();
    }).detach();
    
    return future;
}
} // namespace common::threading