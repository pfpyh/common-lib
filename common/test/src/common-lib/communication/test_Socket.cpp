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

#include "common/communication/Socket.hpp"
#include "common/Exception.hpp"
#include "common/threading/Thread.hpp"
#include "common/Logger.hpp"

#include "test_Port.hpp"

#include <thread>

#if defined(LINUX)
    #include <atomic>
    #include <chrono>
    #include <future>
    #include <memory>
    #include <pthread.h>
    #include <signal.h>
#endif

namespace common::communication::test
{
TEST(test_Socket, send_recv)
{
    // given
    // COMMO-71: dynamic port instead of fixed 8080
    const int32_t port = test_util::findFreeTcpPort();
    const std::string server_msg("SERVER MSG");
    std::string server_rcv_msg;

    const std::string client_msg("CLIENT MSG");
    std::string client_rcv_msg;

    auto server_future = threading::Thread::async([&server_msg, &server_rcv_msg, port]() {
        auto server = Socket::create(SocketType::SERVER);
        server->prepare("127.0.0.1", port);
        server->open();

        const size_t bufferSize = 11;
        char buffer[bufferSize] = {
            0,
        };
        auto readSize = server->read(buffer, bufferSize);
        server_rcv_msg.assign(buffer, 0, readSize);

        server->send(server_msg.c_str(), server_msg.size());
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    auto client_future = threading::Thread::async([&client_msg, &client_rcv_msg, port]() {
        auto client = Socket::create(SocketType::CLIENT);
        client->prepare("127.0.0.1", port);
        client->open();

        client->send(client_msg.c_str(), client_msg.size());

        const size_t bufferSize = 11;
        char buffer[bufferSize] = {
            0,
        };
        auto readSize = client->read(buffer, bufferSize);
        client_rcv_msg.assign(buffer, 0, readSize);
    });

    // when
    server_future.wait();
    client_future.wait();

    // then
    EXPECT_EQ(server_rcv_msg, client_msg);
    EXPECT_EQ(client_rcv_msg, server_msg);
}

#if defined(LINUX)
namespace
{
using namespace std::chrono_literals;

struct SocketPair
{
    std::shared_ptr<Socket> server;
    std::shared_ptr<Socket> client;
};

// Returns a connected server/client pair on the loopback interface.
auto connectPair() -> SocketPair
{
    const int32_t port = test_util::findFreeTcpPort();

    // open() blocks in accept() until a client connects.
    auto accepted = std::async(std::launch::async, [port]() {
        auto server = Socket::create(SocketType::SERVER);
        server->prepare("127.0.0.1", port);
        server->open();
        return server;
    });

    for(int32_t attempt = 0; attempt < 200; ++attempt) {
        std::this_thread::sleep_for(20ms);
        auto client = Socket::create(SocketType::CLIENT);
        client->prepare("127.0.0.1", port);
        try {
            client->open();
        }
        catch(const CommunicationException&) {
            continue;
        }
        return SocketPair{accepted.get(), client};
    }
    throw CommunicationException("test: could not connect");
}

// Delivers SIGUSR1 (without SA_RESTART) to a thread until stopped, so that a blocking call fails with EINTR.
class Interrupter
{
public:
    explicit Interrupter(const pthread_t target)
    {
        struct sigaction action = {};
        action.sa_handler = [](int) {};
        sigaction(SIGUSR1, &action, &_previous);

        _thread = std::thread([this, target]() {
            while(!_stop) {
                pthread_kill(target, SIGUSR1);
                std::this_thread::sleep_for(5ms);
            }
        });
    }
    ~Interrupter()
    {
        _stop = true;
        _thread.join();
        sigaction(SIGUSR1, &_previous, nullptr);
    }

private:
    std::atomic<bool> _stop{false};
    struct sigaction _previous = {};
    std::thread _thread;
};
} // namespace

TEST(test_Socket, timed_read_returns_received_size)
{
    auto pair = connectPair();
    pair.client->send("HELLO", 5);

    char buffer[16] = {};
    const auto readSize = pair.server->read(buffer, sizeof(buffer), 1000);

    ASSERT_EQ(readSize, 5u);
    EXPECT_EQ(std::string(buffer, readSize), "HELLO");
}

TEST(test_Socket, timed_read_returns_zero_on_timeout)
{
    auto pair = connectPair();

    char buffer[16] = {};
    const auto begin = std::chrono::steady_clock::now();
    const auto readSize = pair.server->read(buffer, sizeof(buffer), 200);
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count();

    EXPECT_EQ(readSize, 0u);
    EXPECT_GE(elapsed, 150);
}

TEST(test_Socket, timed_read_accepts_timeout_over_one_second)
{
    auto pair = connectPair();
    auto sender = std::async(std::launch::async, [&pair]() {
        std::this_thread::sleep_for(100ms);
        pair.client->send("HELLO", 5);
    });

    char buffer[16] = {};
    const auto readSize = pair.server->read(buffer, sizeof(buffer), 1500);
    sender.get();

    ASSERT_EQ(readSize, 5u);
    EXPECT_EQ(std::string(buffer, readSize), "HELLO");
}

TEST(test_Socket, timed_read_accepts_large_timeout)
{
    auto pair = connectPair();
    auto sender = std::async(std::launch::async, [&pair]() {
        std::this_thread::sleep_for(100ms);
        pair.client->send("HELLO", 5);
    });

    char buffer[16] = {};
    // millisecond * 1000 overflows uint32_t above about 71.6 minutes.
    const auto readSize = pair.server->read(buffer, sizeof(buffer), 4294968u);
    sender.get();

    ASSERT_EQ(readSize, 5u);
    EXPECT_EQ(std::string(buffer, readSize), "HELLO");
}

TEST(test_Socket, timed_read_survives_interrupts)
{
    auto pair = connectPair();

    char buffer[16] = {};
    size_t readSize = 1;
    const auto begin = std::chrono::steady_clock::now();
    {
        Interrupter interrupter(pthread_self());
        readSize = pair.server->read(buffer, sizeof(buffer), 300);
    }
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count();

    EXPECT_EQ(readSize, 0u);
    EXPECT_GE(elapsed, 250);
}
#endif
} // namespace common::communication::test
