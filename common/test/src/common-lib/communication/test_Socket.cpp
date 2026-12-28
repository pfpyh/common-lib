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

#include <chrono>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#if defined(WIN32)
    #include <winsock2.h>
    #include <ws2tcpip.h>
    #pragma comment(lib, "ws2_32.lib")
#elif defined(LINUX)
    #include <arpa/inet.h>
    #include <dirent.h>
    #include <fcntl.h>
    #include <netinet/in.h>
    #include <pthread.h>
    #include <signal.h>
    #include <sys/resource.h>
    #include <sys/socket.h>
    #include <unistd.h>
#endif

namespace common::communication::test
{
namespace
{
using namespace std::chrono_literals;

struct Pair
{
    std::shared_ptr<Socket> server;
    std::shared_ptr<Socket> client;
};

// Returns a connected server/client pair on the loopback interface.
auto connectPair() -> Pair
{
    const int32_t port = test_util::findFreeTcpPort();

    auto accepted = std::async(std::launch::async, [port]() {
        auto server = Socket::create(SocketType::SERVER);
        server->prepare("127.0.0.1", port);
        server->open();
        return server;
    });

    // The server may not be listening yet, so retry.
    for(int attempt = 0; attempt < 200; ++attempt) {
        std::this_thread::sleep_for(20ms);
        auto client = Socket::create(SocketType::CLIENT);
        client->prepare("127.0.0.1", port);
        try {
            client->open();
        }
        catch(const CommunicationException&) {
            continue;
        }
        return Pair{accepted.get(), client};
    }
    throw CommunicationException("test: could not connect");
}

auto elapsedMs(const std::chrono::steady_clock::time_point begin) -> int64_t
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count();
}

#if defined(LINUX)
auto openFdCount() -> size_t
{
    size_t count = 0;
    DIR* dir = ::opendir("/proc/self/fd");
    while(::readdir(dir) != nullptr) {
        ++count;
    }
    ::closedir(dir);
    return count;
}

// Delivers SIGUSR1 (without SA_RESTART) to a thread until stopped, so that its
// blocking calls fail with EINTR.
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
#endif
} // namespace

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
    EXPECT_EQ(pair.server->read(buffer, sizeof(buffer), 200), 0u);
    EXPECT_GE(elapsedMs(begin), 150);
}

TEST(test_Socket, timed_read_accepts_large_timeout)
{
    auto pair = connectPair();
    auto sender = std::async(std::launch::async, [&pair]() {
        std::this_thread::sleep_for(100ms);
        pair.client->send("HELLO", 5);
    });

    char buffer[16] = {};
    // millisecond * 1000 does not fit in uint32_t.
    EXPECT_EQ(pair.server->read(buffer, sizeof(buffer), 4294968u), 5u);
}

TEST(test_Socket, unconnected_socket_throws)
{
    auto client = Socket::create(SocketType::CLIENT);
    client->prepare("127.0.0.1", test_util::findFreeTcpPort());

    char buffer[16] = {};
    EXPECT_THROW(client->read(buffer, sizeof(buffer)), CommunicationException);
    EXPECT_THROW(client->read(buffer, sizeof(buffer), 100), CommunicationException);
    EXPECT_THROW(client->send("HELLO", 5), CommunicationException);
}

TEST(test_Socket, invalid_address_throws)
{
    const int32_t port = test_util::findFreeTcpPort();

    auto server = Socket::create(SocketType::SERVER);
    server->prepare("not-an-address", port);
    EXPECT_THROW(server->open(), CommunicationException);
    EXPECT_EQ(server->get_socket(), -1);

    auto client = Socket::create(SocketType::CLIENT);
    client->prepare("not-an-address", port);
    EXPECT_THROW(client->open(), CommunicationException);
    EXPECT_EQ(client->get_socket(), -1);
}

TEST(test_Socket, client_open_without_listener_throws)
{
    // findFreeTcpPort() releases the port, so nothing listens on it.
    auto client = Socket::create(SocketType::CLIENT);
    client->prepare("127.0.0.1", test_util::findFreeTcpPort());

    EXPECT_THROW(client->open(), CommunicationException);
    EXPECT_EQ(client->get_socket(), -1);
}

TEST(test_Socket, server_binds_to_given_address)
{
    auto pair = connectPair();

    sockaddr_in bound = {};
#if defined(WIN32)
    int length = sizeof(bound);
    const auto fd = static_cast<SOCKET>(pair.server->get_socket());
#else
    socklen_t length = sizeof(bound);
    const int fd = pair.server->get_socket();
#endif
    ASSERT_EQ(getsockname(fd, reinterpret_cast<sockaddr*>(&bound), &length), 0);
    EXPECT_EQ(bound.sin_addr.s_addr, htonl(INADDR_LOOPBACK));
}

TEST(test_Socket, read_reports_closed_connection)
{
    auto pair = connectPair();
    pair.client->close();

    char buffer[16] = {};
    try {
        pair.server->read(buffer, sizeof(buffer));
        FAIL() << "expected CommunicationException";
    }
    catch(const CommunicationException& e) {
        EXPECT_NE(std::string(e.what()).find("closed by peer"), std::string::npos) << e.what();
    }
}

TEST(test_Socket, send_to_closed_peer_throws)
{
    auto pair = connectPair();
    pair.client->close();

    // The first send may still succeed; the failure shows once the reset arrives.
    EXPECT_THROW(
        {
            for(int attempt = 0; attempt < 100; ++attempt) {
                pair.server->send("HELLO", 5);
                std::this_thread::sleep_for(10ms);
            }
        },
        CommunicationException);
}

TEST(test_Socket, close_twice)
{
    auto pair = connectPair();

    pair.server->close();
    EXPECT_EQ(pair.server->get_socket(), -1);
    EXPECT_NO_THROW(pair.server->close());

    char buffer[16] = {};
    EXPECT_THROW(pair.server->read(buffer, sizeof(buffer)), CommunicationException);
}

#if defined(LINUX)
TEST(test_Socket, close_does_not_close_reused_descriptor)
{
    int reused = -1;
    {
        auto client = Socket::create(SocketType::CLIENT);
        client->prepare("127.0.0.1", test_util::findFreeTcpPort());
        const int fd = client->get_socket();
        client->close();

        reused = ::open("/dev/null", O_RDONLY);
        ASSERT_EQ(reused, fd);
    } // the deleter calls close() again

    EXPECT_NE(::fcntl(reused, F_GETFD), -1);
    ::close(reused);
}

TEST(test_Socket, destruction_releases_all_descriptors)
{
    const auto before = openFdCount();
    {
        auto pair = connectPair();
    }
    EXPECT_EQ(openFdCount(), before);
}

TEST(test_Socket, server_sets_reuse_address)
{
    auto pair = connectPair();

    int value = 0;
    socklen_t length = sizeof(value);
    ASSERT_EQ(getsockopt(pair.server->get_socket(), SOL_SOCKET, SO_REUSEADDR, &value, &length), 0);
    EXPECT_NE(value, 0);
}

TEST(test_Socket, prepare_throws_when_socket_cannot_be_created)
{
    auto client = Socket::create(SocketType::CLIENT);

    rlimit previous = {};
    ASSERT_EQ(getrlimit(RLIMIT_NOFILE, &previous), 0);
    const rlimit none = {0, previous.rlim_max};
    ASSERT_EQ(setrlimit(RLIMIT_NOFILE, &none), 0);

    bool thrown = false;
    try {
        client->prepare("127.0.0.1", 1);
    }
    catch(const CommunicationException&) {
        thrown = true;
    }
    ASSERT_EQ(setrlimit(RLIMIT_NOFILE, &previous), 0);

    EXPECT_TRUE(thrown);
    EXPECT_EQ(client->get_socket(), -1);
}

TEST(test_Socket, prepare_accepts_descriptor_zero)
{
    auto client = Socket::create(SocketType::CLIENT);

    const int saved = ::dup(STDIN_FILENO);
    ASSERT_GE(saved, 0);
    ::close(STDIN_FILENO);

    EXPECT_NO_THROW(client->prepare("127.0.0.1", 1));
    EXPECT_EQ(client->get_socket(), 0);
    client->close();

    ASSERT_EQ(::dup2(saved, STDIN_FILENO), STDIN_FILENO);
    ::close(saved);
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
    EXPECT_EQ(readSize, 0u);
    EXPECT_GE(elapsedMs(begin), 250);
}

TEST(test_Socket, large_transfer_survives_interrupts)
{
    auto pair = connectPair();
    const std::vector<char> sent(8 * 1024 * 1024, 'x');

    auto receiver = std::async(std::launch::async, [&pair, &sent]() {
        std::this_thread::sleep_for(100ms); // let the sender block on a full buffer
        std::vector<char> chunk(64 * 1024);
        size_t received = 0;
        while(received < sent.size()) {
            received += pair.client->read(chunk.data(), chunk.size());
        }
        return received;
    });

    {
        Interrupter interrupter(pthread_self());
        EXPECT_NO_THROW(pair.server->send(sent.data(), sent.size()));
    }
    EXPECT_EQ(receiver.get(), sent.size());
}
#endif
} // namespace common::communication::test
