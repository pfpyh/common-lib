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

#include "common/asio/IOContext.hpp"
#include "common/asio/AsyncUdp.hpp"

#include "test_Port.hpp"
#include "test_StdoutCapture.hpp"

#include <atomic>
#include <chrono>
#include <future>
#include <numeric>
#include <thread>

namespace common::asio::test
{
namespace
{
communication::Connection makeConn(uint32_t port)
{
    communication::Connection conn;
    conn._protocol = communication::Protocol::UDP;
    conn._address = "127.0.0.1";
    conn._port = port;
    return conn;
}

template <typename Predicate>
bool waitUntil(Predicate pred, std::chrono::milliseconds timeout = std::chrono::seconds(2))
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while(std::chrono::steady_clock::now() < deadline) {
        if(pred()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return pred();
}
} // namespace

class test_AsyncUdp : public testing::Test
{
public:
    static auto SetUpTestSuite() -> void
    {
        IOContext::get_instance()->run();
    }
    static auto TearDownTestSuite() -> void
    {
        IOContext::get_instance()->stop();
    }
};

TEST_F(test_AsyncUdp, small_send_receive)
{
    const auto serverConn = makeConn(test_util::findFreeUdpPort());
    const auto clientConn = makeConn(test_util::findFreeUdpPort());
    const std::vector<uint8_t> sendData = {0x01, 0x02, 0x03, 0x04, 0x05};

    auto receivePromise = std::make_shared<std::promise<std::vector<uint8_t>>>();
    auto receiveFuture = receivePromise->get_future();
    auto promiseSet = std::make_shared<std::atomic<bool>>(false);

    auto server = AsyncUdpSocket::create(serverConn);
    server->open();
    server->receive(
        [receivePromise, promiseSet, server](const std::vector<uint8_t>& data, ::asio::ip::udp::endpoint /*sender*/) {
            if(!promiseSet->exchange(true)) {
                receivePromise->set_value(data);
            }
        });

    auto sendPromise = std::make_shared<std::promise<void>>();
    auto sendFuture = sendPromise->get_future();
    auto client = AsyncUdpSocket::create(clientConn);
    client->open();
    client->send(serverConn, sendData, [sendPromise]([[maybe_unused]] size_t bytes) { sendPromise->set_value(); });

    sendFuture.wait();
    EXPECT_EQ(receiveFuture.get(), sendData);

    server->close();
    client->close();
}

TEST_F(test_AsyncUdp, large_size_buffer)
{
    const auto serverConn = makeConn(test_util::findFreeUdpPort());
    const auto clientConn = makeConn(test_util::findFreeUdpPort());

    std::vector<uint8_t> sendData(1400);
    std::iota(sendData.begin(), sendData.end(), 0);

    auto receivePromise = std::make_shared<std::promise<std::vector<uint8_t>>>();
    auto receiveFuture = receivePromise->get_future();
    auto promiseSet = std::make_shared<std::atomic<bool>>(false);

    auto server = AsyncUdpSocket::create(serverConn);
    server->open();
    server->receive(
        [receivePromise, promiseSet, server](const std::vector<uint8_t>& data, ::asio::ip::udp::endpoint /*sender*/) {
            if(!promiseSet->exchange(true)) {
                receivePromise->set_value(data);
            }
        });

    auto sendPromise = std::make_shared<std::promise<void>>();
    auto sendFuture = sendPromise->get_future();
    auto client = AsyncUdpSocket::create(clientConn);
    client->open();
    client->send(serverConn, sendData, [sendPromise]([[maybe_unused]] size_t bytes) { sendPromise->set_value(); });

    sendFuture.wait();
    EXPECT_EQ(receiveFuture.get(), sendData);

    server->close();
    client->close();
}

TEST_F(test_AsyncUdp, multiple_messages_ordered)
{
    const auto serverConn = makeConn(test_util::findFreeUdpPort());
    const auto clientConn = makeConn(test_util::findFreeUdpPort());
    const int messageCount = 5;

    auto receivedMessages = std::make_shared<std::vector<std::vector<uint8_t>>>();
    auto mu = std::make_shared<std::mutex>();
    auto donePromise = std::make_shared<std::promise<void>>();
    auto doneFuture = donePromise->get_future();
    auto promiseSet = std::make_shared<std::atomic<bool>>(false);

    auto server = AsyncUdpSocket::create(serverConn);
    server->open();
    server->receive([receivedMessages, mu, donePromise, promiseSet, messageCount, server](
                        const std::vector<uint8_t>& data, ::asio::ip::udp::endpoint /*sender*/) {
        std::lock_guard<std::mutex> lock(*mu);
        receivedMessages->push_back(data);
        if(static_cast<int>(receivedMessages->size()) == messageCount) {
            if(!promiseSet->exchange(true)) {
                donePromise->set_value();
            }
        }
    });

    auto client = AsyncUdpSocket::create(clientConn);
    client->open();

    auto allSentPromise = std::make_shared<std::promise<void>>();
    auto allSentFuture = allSentPromise->get_future();
    auto counter = std::make_shared<std::atomic<int>>(0);

    for(int i = 0; i < messageCount; ++i) {
        std::vector<uint8_t> msg = {static_cast<uint8_t>(i)};
        client->send(serverConn, msg, [counter, messageCount, allSentPromise]([[maybe_unused]] size_t bytes) {
            if(counter->fetch_add(1) + 1 == messageCount)
                allSentPromise->set_value();
        });
    }

    allSentFuture.wait();
    doneFuture.wait();

    ASSERT_EQ(static_cast<int>(receivedMessages->size()), messageCount);
    for(int i = 0; i < messageCount; ++i) {
        EXPECT_EQ((*receivedMessages)[i], std::vector<uint8_t>{static_cast<uint8_t>(i)});
    }

    server->close();
    client->close();
}

TEST_F(test_AsyncUdp, sender_endpoint_is_delivered)
{
    const auto serverConn = makeConn(test_util::findFreeUdpPort());
    const auto clientConn = makeConn(test_util::findFreeUdpPort());

    using Endpoint = ::asio::ip::udp::endpoint;
    auto endpointPromise = std::make_shared<std::promise<Endpoint>>();
    auto endpointFuture = endpointPromise->get_future();
    auto promiseSet = std::make_shared<std::atomic<bool>>(false);

    auto server = AsyncUdpSocket::create(serverConn);
    server->open();
    server->receive([endpointPromise, promiseSet, server](const std::vector<uint8_t>& /*data*/, Endpoint sender) {
        if(!promiseSet->exchange(true)) {
            endpointPromise->set_value(sender);
        }
    });

    auto client = AsyncUdpSocket::create(clientConn);
    client->open();
    client->send(serverConn, {0x42});

    const auto senderEndpoint = endpointFuture.get();
    EXPECT_EQ(senderEndpoint.address().to_string(), "127.0.0.1");
    EXPECT_EQ(senderEndpoint.port(), clientConn._port);

    server->close();
    client->close();
}

TEST_F(test_AsyncUdp, close_stops_receive_loop)
{
    const auto serverConn = makeConn(test_util::findFreeUdpPort());
    const auto clientConn = makeConn(test_util::findFreeUdpPort());

    auto receiveCount = std::make_shared<std::atomic<int>>(0);
    auto firstReceived = std::make_shared<std::promise<void>>();
    auto firstFuture = firstReceived->get_future();
    auto promiseSet = std::make_shared<std::atomic<bool>>(false);

    auto server = AsyncUdpSocket::create(serverConn);
    server->open();
    server->receive([receiveCount, firstReceived, promiseSet, server](
                        const std::vector<uint8_t>& /*data*/, ::asio::ip::udp::endpoint /*sender*/) {
        receiveCount->fetch_add(1);
        if(!promiseSet->exchange(true)) {
            firstReceived->set_value();
        }
    });

    auto client = AsyncUdpSocket::create(clientConn);
    client->open();
    client->send(serverConn, {0x01});

    firstFuture.wait();
    server->close();

    client->send(serverConn, {0x02});
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    EXPECT_EQ(receiveCount->load(), 1);

    client->close();
}

TEST_F(test_AsyncUdp, send_to_unbound_port_does_not_error)
{
    const auto clientConn = makeConn(test_util::findFreeUdpPort());
    const auto destConn = makeConn(test_util::findFreeUdpPort());

    auto sendPromise = std::make_shared<std::promise<bool>>();
    auto sendFuture = sendPromise->get_future();
    auto promiseSet = std::make_shared<std::atomic<bool>>(false);

    auto client = AsyncUdpSocket::create(clientConn);
    client->open();
    client->send(
        destConn, {0x01, 0x02, 0x03},
        [sendPromise, promiseSet]([[maybe_unused]] size_t bytes) {
            if(!promiseSet->exchange(true)) {
                sendPromise->set_value(true);
            }
        },
        [sendPromise, promiseSet](const ::asio::error_code&) {
            if(!promiseSet->exchange(true)) {
                sendPromise->set_value(false);
            }
        });

    EXPECT_TRUE(sendFuture.get());

    client->close();
}

TEST_F(test_AsyncUdp, buffer_reuse_no_corruption)
{
    const auto serverConn = makeConn(test_util::findFreeUdpPort());
    const auto clientConn = makeConn(test_util::findFreeUdpPort());
    const int messageCount = 50;
    const int payloadSize = 64;

    auto receivedMessages = std::make_shared<std::vector<std::vector<uint8_t>>>();
    auto mu = std::make_shared<std::mutex>();
    auto donePromise = std::make_shared<std::promise<void>>();
    auto doneFuture = donePromise->get_future();
    auto promiseSet = std::make_shared<std::atomic<bool>>(false);

    auto server = AsyncUdpSocket::create(serverConn, payloadSize);
    server->open();
    server->receive([receivedMessages, mu, donePromise, promiseSet, messageCount, server](
                        const std::vector<uint8_t>& data, ::asio::ip::udp::endpoint /*sender*/) {
        std::lock_guard<std::mutex> lock(*mu);
        receivedMessages->push_back(data);
        if(static_cast<int>(receivedMessages->size()) == messageCount)
            if(!promiseSet->exchange(true)) {
                donePromise->set_value();
            }
    });

    auto client = AsyncUdpSocket::create(clientConn);
    client->open();

    auto allSentPromise = std::make_shared<std::promise<void>>();
    auto allSentFuture = allSentPromise->get_future();
    auto sentCounter = std::make_shared<std::atomic<int>>(0);

    for(int i = 0; i < messageCount; ++i) {
        std::vector<uint8_t> payload(payloadSize, static_cast<uint8_t>(i));
        client->send(serverConn, payload, [sentCounter, messageCount, allSentPromise]([[maybe_unused]] size_t bytes) {
            if(sentCounter->fetch_add(1) + 1 == messageCount)
                allSentPromise->set_value();
        });
    }

    allSentFuture.wait();
    const auto status = doneFuture.wait_for(std::chrono::seconds(3));
    ASSERT_EQ(status, std::future_status::ready) << "Not all packets received within timeout";

    std::lock_guard<std::mutex> lock(*mu);
    ASSERT_EQ(static_cast<int>(receivedMessages->size()), messageCount);

    for(const auto& msg : *receivedMessages) {
        ASSERT_EQ(static_cast<int>(msg.size()), payloadSize);

        const uint8_t expected = msg[0];
        for(int j = 1; j < payloadSize; ++j) {
            EXPECT_EQ(msg[j], expected) << "Buffer corruption at byte " << j << ": expected 0x" << std::hex
                                        << static_cast<int>(expected) << " but got 0x" << static_cast<int>(msg[j]);
        }
    }

    server->close();
    client->close();
}

// COMMO-51: the receive loop must not keep the socket alive. Releasing
// the last reference while a receive is pending destroys the socket and
// neither callback fires for datagrams sent afterwards.
TEST_F(test_AsyncUdp, receive_release_destroys_socket_without_error)
{
    const auto serverConn = makeConn(test_util::findFreeUdpPort());
    const auto clientConn = makeConn(test_util::findFreeUdpPort());

    auto receiveCount = std::make_shared<std::atomic<int>>(0);
    auto errorCount = std::make_shared<std::atomic<int>>(0);

    auto server = AsyncUdpSocket::create(serverConn);
    std::weak_ptr<AsyncUdpSocket> weakServer = server;
    server->open();
    // Deliberately do not capture server in the callbacks.
    server->receive(
        [receiveCount](const std::vector<uint8_t>&, ::asio::ip::udp::endpoint) { receiveCount->fetch_add(1); },
        [errorCount](const ::asio::error_code&) { errorCount->fetch_add(1); });
    server.reset(); // no close()

    EXPECT_TRUE(waitUntil([&weakServer]() { return weakServer.expired(); }))
        << "receive loop kept the socket alive after the last reference was released";

    auto client = AsyncUdpSocket::create(clientConn);
    client->open();
    client->send(serverConn, {0x01, 0x02, 0x03});
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_EQ(receiveCount->load(), 0);
    EXPECT_EQ(errorCount->load(), 0);

    client->close();
}

// COMMO-51: closing the socket from inside the receive callback must end
// the loop quietly instead of re-arming on a closed socket.
TEST_F(test_AsyncUdp, close_inside_receive_callback_stops_loop_without_error)
{
    const auto serverConn = makeConn(test_util::findFreeUdpPort());
    const auto clientConn = makeConn(test_util::findFreeUdpPort());

    auto receiveCount = std::make_shared<std::atomic<int>>(0);
    auto errorCount = std::make_shared<std::atomic<int>>(0);

    auto server = AsyncUdpSocket::create(serverConn);
    std::weak_ptr<AsyncUdpSocket> weakServer = server;
    server->open();
    server->receive(
        [receiveCount, weakServer](const std::vector<uint8_t>&, ::asio::ip::udp::endpoint) {
            receiveCount->fetch_add(1);
            if(auto locked = weakServer.lock()) {
                locked->close();
            }
        },
        [errorCount](const ::asio::error_code&) { errorCount->fetch_add(1); });

    auto client = AsyncUdpSocket::create(clientConn);
    client->open();
    client->send(serverConn, {0x01});

    EXPECT_TRUE(waitUntil([receiveCount]() { return receiveCount->load() == 1; }));
    client->send(serverConn, {0x02});
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_EQ(receiveCount->load(), 1);
    EXPECT_EQ(errorCount->load(), 0);

    client->close();
}

// COMMO-96: a bind failure (port already in use) must not escape the
// noexcept open() as an exception (std::terminate). The error is logged
// with LogError and the socket is left closed.
TEST_F(test_AsyncUdp, open_bind_failure_reports_error_and_stays_closed)
{
    const auto port = test_util::findFreeUdpPort();
    // Same wildcard endpoint open() binds (0.0.0.0:port).
    const auto endpoint = ::asio::ip::udp::endpoint(::asio::ip::udp::v4(), port);

    // Occupy the port so open()'s bind fails. A plain socket is enough on
    // Linux; on Windows SO_REUSEADDR lets a later bind to the same port
    // succeed, so the blocker has to use SO_EXCLUSIVEADDRUSE there.
    ::asio::ip::udp::socket blocker(IOContext::get_instance()->get_context(), endpoint.protocol());
#if defined(WIN32)
    const BOOL exclusive = TRUE;
    ASSERT_EQ(::setsockopt(blocker.native_handle(), SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                  reinterpret_cast<const char*>(&exclusive), static_cast<int>(sizeof(exclusive))),
        0);
#endif
    blocker.bind(endpoint);

    auto socket = AsyncUdpSocket::create(makeConn(port));

    test_util::StdoutCapture capture;
    socket->open();
    const auto log = capture.stop();

    EXPECT_NE(log.find("AsyncUdp open failed"), std::string::npos) << log;
    EXPECT_NE(log.find(std::to_string(port)), std::string::npos) << log;

    // The failed socket is left closed: send() reports bad_descriptor
    // instead of sending.
    auto errorPromise = std::make_shared<std::promise<::asio::error_code>>();
    auto errorFuture = errorPromise->get_future();
    auto errorSet = std::make_shared<std::atomic<bool>>(false);
    auto sendCount = std::make_shared<std::atomic<int>>(0);
    socket->send(
        makeConn(port), {0x01}, [sendCount](size_t) { sendCount->fetch_add(1); },
        [errorPromise, errorSet](const ::asio::error_code& ec) {
            if(!errorSet->exchange(true)) {
                errorPromise->set_value(ec);
            }
        });

    ASSERT_EQ(errorFuture.wait_for(std::chrono::seconds(2)), std::future_status::ready);
    // Compare the value only: on Windows the library (DLL) and this executable
    // each hold their own asio error category instance, so error_code == enum
    // compares different category addresses even for the same error.
    const auto sendEc = errorFuture.get();
    EXPECT_EQ(sendEc.value(), static_cast<int>(::asio::error::bad_descriptor)) << sendEc.message();
    EXPECT_EQ(sendCount->load(), 0);

    ::asio::error_code closeEc;
    blocker.close(closeEc);
    socket->close();
}
} // namespace common::asio::test
