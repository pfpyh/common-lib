/**********************************************************************
MIT License

Copyright (c) 2026 Park Younghwan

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
#include "common/asio/AsyncEventBroker.hpp"
#include "common/asio/AsyncTcp.hpp"
#include "common/communication/Event.hpp"

#include "test_Port.hpp"

namespace common::communication::test
{
// COMMO-70: positive waits return as soon as the condition is met, so a generous
// deadline costs nothing on success and only absorbs slow CI hosts. The 1s deadline
// made async_event flaky (run 51514239451). Negative waits (topic_isolation) keep
// their short window on purpose: they assert that nothing arrives.
constexpr auto kWaitTimeout = std::chrono::seconds(10);

struct DataType
{
    int32_t _1 = 0;
    uint8_t _2 = 0;
    unsigned char _3 = 'a';
};

DataType& operator<<(DataType& data, [[maybe_unused]] const Bytes& bytes)
{
    return data;
}

Bytes& operator<<(Bytes& bytes, [[maybe_unused]] const DataType& data)
{
    return bytes;
}

class test_Event : public ::testing::Test
{
public:
    Connection conn;

    void SetUp() override
    {
        conn._protocol = Protocol::TCP;
        conn._address = "127.0.0.1";
        // COMMO-70/71: dynamic port instead of fixed 38000~38009 (avoids collisions between test processes).
        conn._port = test_util::findFreeTcpPort();

        asio::IOContext::get_instance()->run();
        broker = std::make_unique<asio::AsyncEventBroker>();
        broker->run(conn);
    }

    void TearDown() override
    {
        if(broker) {
            broker->stop();
        }
        broker.reset();
        asio::IOContext::get_instance()->stop();
    }

    std::unique_ptr<asio::AsyncEventBroker> broker;
};

TEST_F(test_Event, async_event)
{
    // given
    auto promise = std::make_shared<std::promise<DataType>>();
    auto future = promise->get_future();

    // when
    auto provider = EventPublisher<DataType>::create(conn, static_cast<uint16_t>(10));
    provider->regist();

    auto consumer = EventSubscriber<DataType>::create(conn, static_cast<uint16_t>(10));
    consumer->subscribe([promise](const DataType& data) { promise->set_value(data); },
        [&provider]() { provider->publish(DataType()); });

    // then
    const auto success = future.wait_for(kWaitTimeout);
    ASSERT_TRUE(success == std::future_status::ready);
}

TEST_F(test_Event, topic_isolation)
{
    // given
    auto promise = std::make_shared<std::promise<void>>();
    auto future = promise->get_future();

    auto provider = EventPublisher<DataType>::create(conn, static_cast<uint16_t>(20));
    provider->regist();

    auto consumer = EventSubscriber<DataType>::create(conn, static_cast<uint16_t>(10));
    consumer->subscribe([promise](const DataType&) { promise->set_value(); });

    // when
    // Use a dummy subscriber on topic 20 to guarantee publish happens after broker registration
    auto ready = std::make_shared<std::promise<void>>();
    auto dummy = EventSubscriber<DataType>::create(conn, static_cast<uint16_t>(20));
    dummy->subscribe([](const DataType&) {},
        [&provider, ready]() {
            provider->publish(DataType());
            ready->set_value();
        });
    ready->get_future().wait_for(kWaitTimeout);

    // then
    const auto status = future.wait_for(std::chrono::milliseconds(200));
    ASSERT_EQ(status, std::future_status::timeout);
}

TEST_F(test_Event, multiple_subscribers_same_topic)
{
    // given
    auto promise1 = std::make_shared<std::promise<void>>();
    auto promise2 = std::make_shared<std::promise<void>>();
    auto future1 = promise1->get_future();
    auto future2 = promise2->get_future();

    auto provider = EventPublisher<DataType>::create(conn, static_cast<uint16_t>(10));
    provider->regist();

    // when
    // Publish only after both subscribers have received ACK from the broker
    auto subCount = std::make_shared<std::atomic<int>>(0);
    auto onSubscribed = [&provider, subCount]() {
        if(subCount->fetch_add(1) + 1 == 2) {
            provider->publish(DataType());
        }
    };

    auto consumer1 = EventSubscriber<DataType>::create(conn, static_cast<uint16_t>(10));
    consumer1->subscribe([promise1](const DataType&) { promise1->set_value(); }, onSubscribed);

    auto consumer2 = EventSubscriber<DataType>::create(conn, static_cast<uint16_t>(10));
    consumer2->subscribe([promise2](const DataType&) { promise2->set_value(); }, onSubscribed);

    // then
    ASSERT_EQ(future1.wait_for(kWaitTimeout), std::future_status::ready);
    ASSERT_EQ(future2.wait_for(kWaitTimeout), std::future_status::ready);
}

TEST_F(test_Event, multiple_publishes)
{
    // given
    constexpr int N = 3;
    auto promise = std::make_shared<std::promise<void>>();
    auto future = promise->get_future();
    auto recvCount = std::make_shared<std::atomic<int>>(0);

    auto provider = EventPublisher<DataType>::create(conn, static_cast<uint16_t>(10));
    provider->regist();

    // when
    auto consumer = EventSubscriber<DataType>::create(conn, static_cast<uint16_t>(10));
    consumer->subscribe(
        [recvCount, promise, N](const DataType&) {
            if(recvCount->fetch_add(1) + 1 == N) {
                promise->set_value();
            }
        },
        [&provider, N]() {
            for(int i = 0; i < N; ++i) {
                provider->publish(DataType());
            }
        });

    // then
    ASSERT_EQ(future.wait_for(kWaitTimeout), std::future_status::ready);
    ASSERT_EQ(recvCount->load(), N);
}

TEST_F(test_Event, publish_before_connect)
{
    // given
    auto provider = EventPublisher<DataType>::create(conn, static_cast<uint16_t>(10));

    // when
    ASSERT_NO_THROW(provider->publish(DataType()));

    // then: normal communication still works after the ignored publish
    auto promise = std::make_shared<std::promise<void>>();
    auto future = promise->get_future();

    provider->regist();
    auto consumer = EventSubscriber<DataType>::create(conn, static_cast<uint16_t>(10));
    consumer->subscribe(
        [promise](const DataType&) { promise->set_value(); }, [&provider]() { provider->publish(DataType()); });

    ASSERT_EQ(future.wait_for(kWaitTimeout), std::future_status::ready);
}

// COMMO-88: a publish issued right after regist(), while the connection is still
// in progress, is buffered and delivered once connected instead of being dropped.
TEST_F(test_Event, publish_after_regist_before_connected)
{
    // given: a subscriber already registered on the topic
    auto promise = std::make_shared<std::promise<DataType>>();
    auto future = promise->get_future();
    auto subscribed = std::make_shared<std::promise<void>>();

    auto consumer = EventSubscriber<DataType>::create(conn, static_cast<uint16_t>(10));
    consumer->subscribe(
        [promise](const DataType& data) { promise->set_value(data); }, [subscribed]() { subscribed->set_value(); });
    ASSERT_EQ(subscribed->get_future().wait_for(kWaitTimeout), std::future_status::ready);

    // when: publish immediately after regist(), before the connection completes
    auto provider = EventPublisher<DataType>::create(conn, static_cast<uint16_t>(10));
    provider->regist();
    provider->publish(DataType());

    // then
    ASSERT_EQ(future.wait_for(kWaitTimeout), std::future_status::ready);
}

// COMMO-88: publishes after unregist() are still silently dropped (the queue only covers connecting).
TEST_F(test_Event, publish_after_unregist_is_dropped)
{
    // given: a subscriber already registered on the topic
    auto recvCount = std::make_shared<std::atomic<int>>(0);
    auto subscribed = std::make_shared<std::promise<void>>();

    auto consumer = EventSubscriber<DataType>::create(conn, static_cast<uint16_t>(10));
    consumer->subscribe(
        [recvCount](const DataType&) { recvCount->fetch_add(1); }, [subscribed]() { subscribed->set_value(); });
    ASSERT_EQ(subscribed->get_future().wait_for(kWaitTimeout), std::future_status::ready);

    // when: regist() then unregist(), then publish
    auto provider = EventPublisher<DataType>::create(conn, static_cast<uint16_t>(10));
    provider->regist();
    provider->unregist();
    ASSERT_NO_THROW(provider->publish(DataType()));

    // then: nothing is delivered
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    ASSERT_EQ(recvCount->load(), 0);
}

TEST_F(test_Event, double_regist)
{
    // given
    // Skipped in strict mode: the second regist() triggers std::abort inside
    // an IOContext worker thread, which cannot be caught via ASSERT_DEATH (fork-based)
#if !STRICT_MODE_ENABLED
    auto recvCount = std::make_shared<std::atomic<int>>(0);
    auto promise = std::make_shared<std::promise<void>>();
    auto future = promise->get_future();

    auto provider = EventPublisher<DataType>::create(conn, static_cast<uint16_t>(10));
    provider->regist();

    // when
    auto consumer = EventSubscriber<DataType>::create(conn, static_cast<uint16_t>(10));
    consumer->subscribe([recvCount](const DataType&) { recvCount->fetch_add(1); },
        [&provider, promise]() {
            provider->regist();
            provider->publish(DataType());
            promise->set_value();
        });

    // then
    ASSERT_EQ(future.wait_for(kWaitTimeout), std::future_status::ready);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    ASSERT_EQ(recvCount->load(), 1);
#endif
}

TEST_F(test_Event, double_subscribe)
{
    // given
    // Skipped in strict mode: the second subscribe() triggers std::abort inside
    // an IOContext worker thread, which cannot be caught via ASSERT_DEATH (fork-based)
#if !STRICT_MODE_ENABLED
    auto recvCount = std::make_shared<std::atomic<int>>(0);
    auto promise = std::make_shared<std::promise<void>>();
    auto future = promise->get_future();

    auto provider = EventPublisher<DataType>::create(conn, static_cast<uint16_t>(10));
    provider->regist();

    // when
    auto consumer = EventSubscriber<DataType>::create(conn, static_cast<uint16_t>(10));
    consumer->subscribe([recvCount](const DataType&) { recvCount->fetch_add(1); },
        [&consumer, &provider, promise, recvCount]() {
            consumer->subscribe([recvCount](const DataType&) { recvCount->fetch_add(1); });
            provider->publish(DataType());
            promise->set_value();
        });

    // then
    future.wait_for(kWaitTimeout);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    ASSERT_EQ(recvCount->load(), 1);
#endif
}

TEST_F(test_Event, unsubscribe)
{
    // given
    auto recvCount = std::make_shared<std::atomic<int>>(0);
    auto firstRecv = std::make_shared<std::promise<void>>();
    auto firstFuture = firstRecv->get_future();

    auto provider = EventPublisher<DataType>::create(conn, static_cast<uint16_t>(10));
    provider->regist();

    auto consumer = EventSubscriber<DataType>::create(conn, static_cast<uint16_t>(10));
    consumer->subscribe(
        [recvCount, firstRecv](const DataType&) {
            if(recvCount->fetch_add(1) == 0) {
                firstRecv->set_value();
            }
        },
        [&provider]() { provider->publish(DataType()); });

    ASSERT_EQ(firstFuture.wait_for(kWaitTimeout), std::future_status::ready);

    // when
    consumer->unsubscribe();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    provider->publish(DataType());

    // then
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    ASSERT_EQ(recvCount->load(), 1);
}

// COMMO-51: destroying the broker without stop() must close the listening
// port (the accept loop holds only a weak_ptr to the listener and the
// accept callback captures the registry, not the broker), so a later
// connection attempt is refused instead of being accepted by a dead broker.
TEST_F(test_Event, broker_destroy_without_stop_refuses_new_connections)
{
    broker.reset(); // deliberately no stop()

    auto connectCount = std::make_shared<std::atomic<int>>(0);
    auto errorCount = std::make_shared<std::atomic<int>>(0);

    auto clientSocket = asio::AsyncTcpSocket::create(conn);
    clientSocket->connect(
        [connectCount]() { connectCount->fetch_add(1); }, [errorCount](const auto&) { errorCount->fetch_add(1); });

    // 10s: on Windows a refused localhost connect can take over 2s to report.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while(errorCount->load() == 0 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_EQ(errorCount->load(), 1);
    EXPECT_EQ(connectCount->load(), 0);
}
} // namespace common::communication::test
