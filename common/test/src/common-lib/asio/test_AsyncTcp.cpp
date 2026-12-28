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
#include "common/asio/AsyncTcp.hpp"
#include "common/Logger.hpp"

#include "test_Port.hpp"
#include "test_StdoutCapture.hpp"

#include <asio/connect.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/write.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>
#include <mutex>
#include <numeric>
#include <thread>

namespace common::asio::test
{
namespace
{
communication::Connection makeConn(uint32_t port)
{
    communication::Connection conn;
    conn._protocol = communication::Protocol::TCP;
    conn._address = "127.0.0.1";
    conn._port = port;
    return conn;
}

template <typename Predicate>
// 10s: on Windows a refused localhost connect can take over 2s to
// report (SYN retransmission), which made the connect-error and
// listener-release tests flaky in CI at a 2s deadline.
bool waitUntil(Predicate pred, std::chrono::milliseconds timeout = std::chrono::seconds(10))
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

class test_AsyncTcp : public testing::Test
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

TEST_F(test_AsyncTcp, small_send_receive)
{
    const auto conn = makeConn(test_util::findFreeTcpPort());
    const std::vector<uint8_t> sendData = {0x01, 0x02, 0x03, 0x04, 0x05};

    auto receivePromise = std::make_shared<std::promise<std::vector<uint8_t>>>();
    auto receiveFuture = receivePromise->get_future();
    auto promiseSet = std::make_shared<std::atomic<bool>>(false);

    auto listener = AsyncTcpListener::create(conn);
    listener->listen([receivePromise, promiseSet](std::shared_ptr<AsyncTcpSocket> client) {
        client->receive([receivePromise, promiseSet, client](const std::vector<uint8_t>& buffer) {
            if(!promiseSet->exchange(true)) {
                receivePromise->set_value(buffer);
            }
        });
    });

    auto sendPromise = std::make_shared<std::promise<void>>();
    auto sendFuture = sendPromise->get_future();
    auto clientSocket = AsyncTcpSocket::create(conn);
    clientSocket->connect([clientSocket, sendData, sendPromise]() {
        clientSocket->send(sendData, [sendPromise]([[maybe_unused]] size_t bytes) { sendPromise->set_value(); });
    });

    sendFuture.wait();
    EXPECT_EQ(receiveFuture.get(), sendData);

    listener->stop();
}

TEST_F(test_AsyncTcp, large_size_buffer)
{
    const auto conn = makeConn(test_util::findFreeTcpPort());

    std::vector<uint8_t> sendData(10000);
    std::iota(sendData.begin(), sendData.end(), 0);

    auto receivePromise = std::make_shared<std::promise<std::vector<uint8_t>>>();
    auto receiveFuture = receivePromise->get_future();
    auto promiseSet = std::make_shared<std::atomic<bool>>(false);

    auto listener = AsyncTcpListener::create(conn);
    listener->listen([receivePromise, promiseSet](std::shared_ptr<AsyncTcpSocket> client) {
        client->receive([receivePromise, promiseSet, client](const std::vector<uint8_t>& buffer) {
            if(!promiseSet->exchange(true)) {
                receivePromise->set_value(buffer);
            }
        });
    });

    auto sendPromise = std::make_shared<std::promise<void>>();
    auto sendFuture = sendPromise->get_future();
    auto clientSocket = AsyncTcpSocket::create(conn);
    clientSocket->connect([clientSocket, sendData, sendPromise]() {
        clientSocket->send(sendData, [sendPromise]([[maybe_unused]] size_t bytes) { sendPromise->set_value(); });
    });

    sendFuture.wait();
    EXPECT_EQ(receiveFuture.get(), sendData);

    listener->stop();
}

TEST_F(test_AsyncTcp, multiple_messages_ordered)
{
    const auto conn = makeConn(test_util::findFreeTcpPort());
    const int messageCount = 5;

    auto receivedMessages = std::make_shared<std::vector<std::vector<uint8_t>>>();
    auto mu = std::make_shared<std::mutex>();
    auto donePromise = std::make_shared<std::promise<void>>();
    auto doneFuture = donePromise->get_future();
    auto promiseSet = std::make_shared<std::atomic<bool>>(false);

    auto listener = AsyncTcpListener::create(conn);
    listener->listen(
        [receivedMessages, mu, donePromise, promiseSet, messageCount](std::shared_ptr<AsyncTcpSocket> client) {
            client->receive([receivedMessages, mu, donePromise, promiseSet, messageCount, client](
                                const std::vector<uint8_t>& buffer) {
                std::lock_guard<std::mutex> lock(*mu);
                receivedMessages->push_back(buffer);
                if(static_cast<int>(receivedMessages->size()) == messageCount) {
                    if(!promiseSet->exchange(true)) {
                        donePromise->set_value();
                    }
                }
            });
        });

    auto clientSocket = AsyncTcpSocket::create(conn);
    auto allSentPromise = std::make_shared<std::promise<void>>();
    auto allSentFuture = allSentPromise->get_future();

    clientSocket->connect([clientSocket, messageCount, allSentPromise]() {
        auto counter = std::make_shared<std::atomic<int>>(0);
        for(int i = 0; i < messageCount; ++i) {
            std::vector<uint8_t> msg = {static_cast<uint8_t>(i)};
            clientSocket->send(msg, [counter, messageCount, allSentPromise]([[maybe_unused]] size_t bytes) {
                if(counter->fetch_add(1) + 1 == messageCount)
                    allSentPromise->set_value();
            });
        }
    });

    allSentFuture.wait();
    doneFuture.wait();

    ASSERT_EQ(static_cast<int>(receivedMessages->size()), messageCount);
    for(int i = 0; i < messageCount; ++i) {
        EXPECT_EQ((*receivedMessages)[i], std::vector<uint8_t>{static_cast<uint8_t>(i)});
    }

    listener->stop();
}

TEST_F(test_AsyncTcp, connect_to_invalid_address)
{
    communication::Connection conn;
    conn._protocol = communication::Protocol::TCP;
    conn._address = "127.0.0.1";
    conn._port = test_util::findFreeTcpPort(); // nothing listens here

    auto errorPromise = std::make_shared<std::promise<bool>>();
    auto errorFuture = errorPromise->get_future();
    auto promiseSet = std::make_shared<std::atomic<bool>>(false);

    auto clientSocket = AsyncTcpSocket::create(conn);
    clientSocket->connect([]() { FAIL() << "Should not connect"; },
        [errorPromise, promiseSet](const auto&) {
            if(!promiseSet->exchange(true)) {
                errorPromise->set_value(true);
            }
        });

    EXPECT_TRUE(errorFuture.get());
}

TEST_F(test_AsyncTcp, disconnect_triggers_eof_on_receiver)
{
    const auto conn = makeConn(test_util::findFreeTcpPort());

    auto eofPromise = std::make_shared<std::promise<bool>>();
    auto eofFuture = eofPromise->get_future();
    auto promiseSet = std::make_shared<std::atomic<bool>>(false);

    auto listener = AsyncTcpListener::create(conn);
    listener->listen([eofPromise, promiseSet](std::shared_ptr<AsyncTcpSocket> client) {
        client->receive([client]([[maybe_unused]] const std::vector<uint8_t>& buffer) {},
            [eofPromise, promiseSet](const auto& ec) {
                LogInfo << "Called:" << ec;
                if(ec == ErrorCode::END_OF_FILE || ec == ErrorCode::CONNECTION_LOST) {
                    if(!promiseSet->exchange(true)) {
                        eofPromise->set_value(true);
                    }
                }
            });
    });

    auto connectPromise = std::make_shared<std::promise<void>>();
    auto connectFuture = connectPromise->get_future();
    auto clientSocket = AsyncTcpSocket::create(conn);
    clientSocket->connect([connectPromise]() { connectPromise->set_value(); });
    connectFuture.wait();

    clientSocket->disconnect();

    EXPECT_TRUE(eofFuture.get());

    listener->stop();
}

TEST_F(test_AsyncTcp, double_connect_is_ignored)
{
    const auto conn = makeConn(test_util::findFreeTcpPort());

    auto listener = AsyncTcpListener::create(conn);
    listener->listen([]([[maybe_unused]] std::shared_ptr<AsyncTcpSocket> client) {});

    auto connectCount = std::make_shared<std::atomic<int>>(0);
    auto firstConnect = std::make_shared<std::promise<void>>();
    auto firstFuture = firstConnect->get_future();

    auto clientSocket = AsyncTcpSocket::create(conn);
    clientSocket->connect([clientSocket, connectCount, firstConnect, conn]() {
        connectCount->fetch_add(1);
        firstConnect->set_value();

        clientSocket->connect([connectCount]() { connectCount->fetch_add(1); });
    });

    firstFuture.wait();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    EXPECT_EQ(connectCount->load(), 1);

    listener->stop();
}

// COMMO-51: the receive loop must not keep the socket alive. Releasing
// the last reference while a header read is pending destroys the socket
// and neither callback fires afterwards.
TEST_F(test_AsyncTcp, receive_release_destroys_socket_without_error)
{
    const auto conn = makeConn(test_util::findFreeTcpPort());

    auto receiveCount = std::make_shared<std::atomic<int>>(0);
    auto errorCount = std::make_shared<std::atomic<int>>(0);
    auto accepted = std::make_shared<std::promise<std::shared_ptr<AsyncTcpSocket>>>();
    auto acceptedFuture = accepted->get_future();
    auto promiseSet = std::make_shared<std::atomic<bool>>(false);

    auto listener = AsyncTcpListener::create(conn);
    listener->listen([accepted, promiseSet, receiveCount, errorCount](std::shared_ptr<AsyncTcpSocket> client) {
        // Deliberately do not capture client in the receive callbacks:
        // only the reference handed to the test keeps the socket alive.
        client->receive([receiveCount](const std::vector<uint8_t>&) { receiveCount->fetch_add(1); },
            [errorCount](const auto&) { errorCount->fetch_add(1); });
        if(!promiseSet->exchange(true)) {
            accepted->set_value(client);
        }
    });

    auto clientSocket = AsyncTcpSocket::create(conn);
    auto connectPromise = std::make_shared<std::promise<void>>();
    auto connectFuture = connectPromise->get_future();
    clientSocket->connect([connectPromise]() { connectPromise->set_value(); });
    connectFuture.wait();

    auto serverSocket = acceptedFuture.get();
    std::weak_ptr<AsyncTcpSocket> weakServer = serverSocket;
    serverSocket.reset();

    EXPECT_TRUE(waitUntil([&weakServer]() { return weakServer.expired(); }))
        << "receive loop kept the socket alive after the last reference was released";

    clientSocket->send({0x01, 0x02, 0x03});
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_EQ(receiveCount->load(), 0);
    EXPECT_EQ(errorCount->load(), 0);

    listener->stop();
}

// COMMO-51: same as above, but released while a payload read is pending
// (header already consumed, payload incomplete).
TEST_F(test_AsyncTcp, receive_release_during_payload_destroys_socket_without_error)
{
    const auto conn = makeConn(test_util::findFreeTcpPort());

    auto receiveCount = std::make_shared<std::atomic<int>>(0);
    auto errorCount = std::make_shared<std::atomic<int>>(0);
    auto accepted = std::make_shared<std::promise<std::shared_ptr<AsyncTcpSocket>>>();
    auto acceptedFuture = accepted->get_future();
    auto promiseSet = std::make_shared<std::atomic<bool>>(false);

    auto listener = AsyncTcpListener::create(conn);
    listener->listen([accepted, promiseSet, receiveCount, errorCount](std::shared_ptr<AsyncTcpSocket> client) {
        client->receive([receiveCount](const std::vector<uint8_t>&) { receiveCount->fetch_add(1); },
            [errorCount](const auto&) { errorCount->fetch_add(1); });
        if(!promiseSet->exchange(true)) {
            accepted->set_value(client);
        }
    });

    // Raw peer: send a header declaring 10 payload bytes, then only 2.
    ::asio::ip::tcp::socket raw(IOContext::get_instance()->get_context());
    ::asio::connect(raw, ::asio::ip::tcp::resolver(IOContext::get_instance()->get_context())
                             .resolve(conn._address, std::to_string(conn._port)));
    const std::vector<uint8_t> partial = {10, 0, 0, 0, 0xAA, 0xBB};
    ::asio::write(raw, ::asio::buffer(partial));

    auto serverSocket = acceptedFuture.get();
    // Give the header read time to complete so the payload read is pending.
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    std::weak_ptr<AsyncTcpSocket> weakServer = serverSocket;
    serverSocket.reset();

    EXPECT_TRUE(waitUntil([&weakServer]() { return weakServer.expired(); }))
        << "payload read kept the socket alive after the last reference was released";

    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_EQ(receiveCount->load(), 0);
    EXPECT_EQ(errorCount->load(), 0);

    raw.close();
    listener->stop();
}

// COMMO-51: disconnect() cancelling a pending receive is a deliberate
// shutdown and must not invoke onError (header phase).
TEST_F(test_AsyncTcp, disconnect_during_receive_does_not_call_on_error)
{
    const auto conn = makeConn(test_util::findFreeTcpPort());

    auto errorCount = std::make_shared<std::atomic<int>>(0);
    auto accepted = std::make_shared<std::promise<std::shared_ptr<AsyncTcpSocket>>>();
    auto acceptedFuture = accepted->get_future();
    auto promiseSet = std::make_shared<std::atomic<bool>>(false);

    auto listener = AsyncTcpListener::create(conn);
    listener->listen([accepted, promiseSet, errorCount](std::shared_ptr<AsyncTcpSocket> client) {
        client->receive([](const std::vector<uint8_t>&) {}, [errorCount](const auto&) { errorCount->fetch_add(1); });
        if(!promiseSet->exchange(true)) {
            accepted->set_value(client);
        }
    });

    auto clientSocket = AsyncTcpSocket::create(conn);
    auto connectPromise = std::make_shared<std::promise<void>>();
    auto connectFuture = connectPromise->get_future();
    clientSocket->connect([connectPromise]() { connectPromise->set_value(); });
    connectFuture.wait();

    auto serverSocket = acceptedFuture.get();
    serverSocket->disconnect();

    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_EQ(errorCount->load(), 0);

    listener->stop();
}

// COMMO-51: disconnect() during the payload phase is silent as well.
TEST_F(test_AsyncTcp, disconnect_during_payload_does_not_call_on_error)
{
    const auto conn = makeConn(test_util::findFreeTcpPort());

    auto errorCount = std::make_shared<std::atomic<int>>(0);
    auto accepted = std::make_shared<std::promise<std::shared_ptr<AsyncTcpSocket>>>();
    auto acceptedFuture = accepted->get_future();
    auto promiseSet = std::make_shared<std::atomic<bool>>(false);

    auto listener = AsyncTcpListener::create(conn);
    listener->listen([accepted, promiseSet, errorCount](std::shared_ptr<AsyncTcpSocket> client) {
        client->receive([](const std::vector<uint8_t>&) {}, [errorCount](const auto&) { errorCount->fetch_add(1); });
        if(!promiseSet->exchange(true)) {
            accepted->set_value(client);
        }
    });

    ::asio::ip::tcp::socket raw(IOContext::get_instance()->get_context());
    ::asio::connect(raw, ::asio::ip::tcp::resolver(IOContext::get_instance()->get_context())
                             .resolve(conn._address, std::to_string(conn._port)));
    const std::vector<uint8_t> partial = {10, 0, 0, 0, 0xAA, 0xBB};
    ::asio::write(raw, ::asio::buffer(partial));

    auto serverSocket = acceptedFuture.get();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    serverSocket->disconnect();

    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    EXPECT_EQ(errorCount->load(), 0);

    raw.close();
    listener->stop();
}

// COMMO-51: connect is one-shot, so the socket keeps itself alive until
// the completion callback has run even if the caller releases its
// reference immediately after connect().
TEST_F(test_AsyncTcp, connect_release_before_completion_still_calls_back)
{
    const auto conn = makeConn(test_util::findFreeTcpPort());

    auto listener = AsyncTcpListener::create(conn);
    listener->listen([](std::shared_ptr<AsyncTcpSocket>) {});

    auto connectCount = std::make_shared<std::atomic<int>>(0);
    auto errorCount = std::make_shared<std::atomic<int>>(0);

    auto clientSocket = AsyncTcpSocket::create(conn);
    std::weak_ptr<AsyncTcpSocket> weakClient = clientSocket;
    // The callbacks deliberately do not capture clientSocket.
    clientSocket->connect(
        [connectCount]() { connectCount->fetch_add(1); }, [errorCount](const auto&) { errorCount->fetch_add(1); });
    clientSocket.reset();

    EXPECT_TRUE(waitUntil([connectCount]() { return connectCount->load() == 1; }));
    EXPECT_EQ(errorCount->load(), 0);
    // After the callback, nothing keeps the socket alive any more.
    EXPECT_TRUE(waitUntil([&weakClient]() { return weakClient.expired(); }));

    listener->stop();
}

TEST_F(test_AsyncTcp, connect_error_release_before_completion_still_calls_back)
{
    const auto conn = makeConn(test_util::findFreeTcpPort()); // nothing listens here

    auto connectCount = std::make_shared<std::atomic<int>>(0);
    auto errorCount = std::make_shared<std::atomic<int>>(0);

    auto clientSocket = AsyncTcpSocket::create(conn);
    std::weak_ptr<AsyncTcpSocket> weakClient = clientSocket;
    clientSocket->connect(
        [connectCount]() { connectCount->fetch_add(1); }, [errorCount](const auto&) { errorCount->fetch_add(1); });
    clientSocket.reset();

    EXPECT_TRUE(waitUntil([errorCount]() { return errorCount->load() == 1; }));
    EXPECT_EQ(connectCount->load(), 0);
    EXPECT_TRUE(waitUntil([&weakClient]() { return weakClient.expired(); }));
}

// COMMO-51: the accept loop must not keep the listener alive. Releasing
// the last reference without stop() destroys the listener, closes the
// port, and later connection attempts are refused.
TEST_F(test_AsyncTcp, listener_release_without_stop_closes_port)
{
    const auto conn = makeConn(test_util::findFreeTcpPort());

    auto acceptCount = std::make_shared<std::atomic<int>>(0);

    auto listener = AsyncTcpListener::create(conn);
    std::weak_ptr<AsyncTcpListener> weakListener = listener;
    listener->listen([acceptCount](std::shared_ptr<AsyncTcpSocket>) { acceptCount->fetch_add(1); });
    listener.reset(); // no stop()

    EXPECT_TRUE(waitUntil([&weakListener]() { return weakListener.expired(); }))
        << "accept loop kept the listener alive after the last reference was released";

    auto connectCount = std::make_shared<std::atomic<int>>(0);
    auto errorCount = std::make_shared<std::atomic<int>>(0);
    auto clientSocket = AsyncTcpSocket::create(conn);
    clientSocket->connect(
        [connectCount]() { connectCount->fetch_add(1); }, [errorCount](const auto&) { errorCount->fetch_add(1); });

    EXPECT_TRUE(waitUntil([errorCount]() { return errorCount->load() == 1; }));
    EXPECT_EQ(connectCount->load(), 0);
    EXPECT_EQ(acceptCount->load(), 0);
}
// COMMO-59: concurrent send() calls from many threads must not interleave
// length-prefix frames. Each message is large enough to need several
// async_write steps and filled with a single byte value, so any
// interleaving shows up as a corrupted (mixed-byte) or mis-sized message.
TEST_F(test_AsyncTcp, concurrent_sends_do_not_interleave_frames)
{
    const auto conn = makeConn(test_util::findFreeTcpPort());
    const int threadCount = 8;
    const int perThread = 10;
    const int messageCount = threadCount * perThread;
    const size_t messageSize = 64 * 1024;

    auto received = std::make_shared<std::vector<std::vector<uint8_t>>>();
    auto mu = std::make_shared<std::mutex>();
    auto done = std::make_shared<std::promise<void>>();
    auto doneFuture = done->get_future();
    auto doneSet = std::make_shared<std::atomic<bool>>(false);

    auto listener = AsyncTcpListener::create(conn);
    listener->listen([received, mu, done, doneSet, messageCount](std::shared_ptr<AsyncTcpSocket> client) {
        client->receive([received, mu, done, doneSet, messageCount, client](const std::vector<uint8_t>& buffer) {
            std::lock_guard<std::mutex> lock(*mu);
            received->push_back(buffer);
            if(static_cast<int>(received->size()) == messageCount && !doneSet->exchange(true)) {
                done->set_value();
            }
        });
    });

    auto clientSocket = AsyncTcpSocket::create(conn);
    auto connected = std::make_shared<std::promise<void>>();
    auto connectedFuture = connected->get_future();
    clientSocket->connect([connected]() { connected->set_value(); });
    connectedFuture.wait();

    auto sendErrors = std::make_shared<std::atomic<int>>(0);
    std::vector<std::thread> senders;
    for(int t = 0; t < threadCount; ++t) {
        senders.emplace_back([clientSocket, sendErrors, t, perThread, messageSize]() {
            const std::vector<uint8_t> msg(messageSize, static_cast<uint8_t>(t + 1));
            for(int i = 0; i < perThread; ++i) {
                clientSocket->send(msg, nullptr, [sendErrors](const auto&) { sendErrors->fetch_add(1); });
            }
        });
    }
    for(auto& sender : senders) {
        sender.join();
    }

    ASSERT_TRUE(waitUntil([received, mu, messageCount]() {
        std::lock_guard<std::mutex> lock(*mu);
        return static_cast<int>(received->size()) == messageCount;
    }));
    EXPECT_EQ(sendErrors->load(), 0);

    std::lock_guard<std::mutex> lock(*mu);
    std::vector<int> counts(threadCount + 1, 0);
    for(const auto& msg : *received) {
        ASSERT_EQ(msg.size(), messageSize);
        const auto value = msg.front();
        ASSERT_GE(value, 1);
        ASSERT_LE(value, threadCount);
        EXPECT_TRUE(std::all_of(msg.begin(), msg.end(), [value](uint8_t byte) { return byte == value; }))
            << "frame interleaved with another send";
        counts[value]++;
    }
    for(int t = 1; t <= threadCount; ++t) {
        EXPECT_EQ(counts[t], perThread);
    }

    listener->stop();
}

// COMMO-96: a bind failure (port already in use) must not escape the
// noexcept listen() as an exception (std::terminate). The error is
// reported with LogError and the listener stays not accepting.
TEST_F(test_AsyncTcp, listen_bind_failure_reports_error_and_stays_stopped)
{
    const auto port = test_util::findFreeTcpPort();
    const auto endpoint = ::asio::ip::tcp::endpoint(::asio::ip::make_address("127.0.0.1"), port);

    // Occupy the port without SO_REUSEADDR so the listener's bind fails.
    ::asio::ip::tcp::acceptor blocker(IOContext::get_instance()->get_context(), endpoint, false);

    auto acceptCount = std::make_shared<std::atomic<int>>(0);
    auto listener = AsyncTcpListener::create(makeConn(port));

    test_util::StdoutCapture capture;
    listener->listen([acceptCount](std::shared_ptr<AsyncTcpSocket>) { acceptCount->fetch_add(1); });
    const auto log = capture.stop();

    EXPECT_NE(log.find("AsyncTcp listen failed"), std::string::npos) << log;
    EXPECT_NE(log.find(std::to_string(port)), std::string::npos) << log;
    EXPECT_EQ(acceptCount->load(), 0);

    // The failed listener holds no acceptor: once the blocker releases
    // the port, connecting to it is refused.
    ::asio::error_code closeEc;
    blocker.close(closeEc);

    auto connectCount = std::make_shared<std::atomic<int>>(0);
    auto errorCount = std::make_shared<std::atomic<int>>(0);
    auto clientSocket = AsyncTcpSocket::create(makeConn(port));
    clientSocket->connect(
        [connectCount]() { connectCount->fetch_add(1); }, [errorCount](const auto&) { errorCount->fetch_add(1); });

    EXPECT_TRUE(waitUntil([errorCount]() { return errorCount->load() == 1; }));
    EXPECT_EQ(connectCount->load(), 0);
    EXPECT_EQ(acceptCount->load(), 0);

    listener->stop();
}

// COMMO-96: an invalid listen address is reported the same way (no
// exception from the noexcept listen()) and the listener stays stopped.
TEST_F(test_AsyncTcp, listen_invalid_address_reports_error_and_stays_stopped)
{
    auto conn = makeConn(test_util::findFreeTcpPort());
    conn._address = "not-an-ip-address";

    auto acceptCount = std::make_shared<std::atomic<int>>(0);
    auto listener = AsyncTcpListener::create(conn);

    test_util::StdoutCapture capture;
    listener->listen([acceptCount](std::shared_ptr<AsyncTcpSocket>) { acceptCount->fetch_add(1); });
    const auto log = capture.stop();

    EXPECT_NE(log.find("AsyncTcp listen failed"), std::string::npos) << log;
    EXPECT_NE(log.find("not-an-ip-address"), std::string::npos) << log;
    EXPECT_EQ(acceptCount->load(), 0);

    listener->stop();
}
} // namespace common::asio::test
