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

#include "common/asio/AsyncEventTransport.hpp"
#include "common/communication/EventFrame.hpp"
#include "common/Logger.hpp"

namespace common::asio
{
auto TcpTransport::connect() -> void
{
    if(_socket) {
        LogDebug << "connection already established";
        if constexpr(STRICT_MODE_ENABLED) {
            std::abort();
        }
        return;
    }
    _socket = AsyncTcpSocket::create(_conn);
    _state.store(State::Connecting);

    auto self = shared_from_this();
    _socket->connect(
        [self]() {
            LogDebug << "connected to broker";
            ::asio::post(self->_strand, [self]() {
                if(self->_state.load() != State::Connecting) {
                    return; // disconnected while connecting
                }
                self->_state.store(State::Connected);
                self->flushPending();
            });
        },
        [self](const auto& ec) {
            LogError << "connect: " << ec;
            ::asio::post(self->_strand, [self]() {
                if(self->_state.load() != State::Connecting) {
                    return;
                }
                self->_state.store(State::Disconnected);
                self->discardPending("connect failed");
            });
        });
}

auto TcpTransport::connected() -> bool
{
    return _state.load() == State::Connected;
}

auto TcpTransport::disconnect() -> void
{
    using namespace common::communication;

    ::asio::post(_strand, [self = shared_from_this()]() {
        self->_state.store(State::Disconnected);
        self->discardPending("disconnect");
        if(!self->_socket) {
            return;
        }

        self->_socket->disconnect();
        self->_socket.reset();
    });
}

auto TcpTransport::publish(const Bytes& payload) -> void
{
    using namespace common::communication;

    // Decide at call time so a publish issued before connect() (or after disconnect() has completed)
    // is dropped instead of being queued by a later connect().
    if(_state.load() == State::Disconnected) {
        LogDebug << "event is not connected";
        return;
    }

    auto self = shared_from_this();
    ::asio::post(_strand, [self, payload]() {
        switch(self->_state.load()) {
            case State::Connected:
                self->sendData(payload);
                return;
            case State::Connecting:
                if(self->_pendingPublishes.size() >= kMaxPendingPublishes) {
                    LogWarn << "pending publish queue is full (" << kMaxPendingPublishes << "), dropping event: topic "
                            << self->_topic;
                    return;
                }
                self->_pendingPublishes.push_back(payload);
                return;
            case State::Disconnected:
                break;
        }
        LogDebug << "event is not connected";
    });
}

auto TcpTransport::sendData(const Bytes& payload) -> void
{
    using namespace common::communication;

    if(!_socket) {
        LogDebug << "event is not connected";
        return;
    }

    _socket->send(Frame::make(_topic, Frame::DATA, payload), nullptr, [](const auto& ec) {
        if(ec) {
            LogError << "send error: " << ec;
        }
    });
}

auto TcpTransport::flushPending() -> void
{
    auto pending = std::move(_pendingPublishes);
    _pendingPublishes.clear();
    if(pending.empty()) {
        return;
    }
    LogDebug << "flushing " << pending.size() << " pending publish(es) to broker";
    for(const auto& payload : pending) {
        sendData(payload);
    }
}

auto TcpTransport::discardPending(const char* reason) -> void
{
    if(_pendingPublishes.empty()) {
        return;
    }
    const auto count = _pendingPublishes.size();
    _pendingPublishes.clear();
    LogWarn << "discarded " << count << " pending publish(es) (" << reason << "): topic " << _topic;
}

auto TcpTransport::subscribe(communication::onMessage onMessageHandler, communication::onSubscribed onSubscribedHandler)
    -> void
{
    using namespace common::communication;

    if(_socket) {
        LogDebug << "connection already established";
        if constexpr(STRICT_MODE_ENABLED) {
            std::abort();
        }
        return;
    }
    _socket = AsyncTcpSocket::create(_conn);
    _state.store(State::Connecting);

    auto self = shared_from_this();
    _socket->connect(
        [self, onMessage = std::move(onMessageHandler), onSubscribed = std::move(onSubscribedHandler)]() mutable {
            // Serialize the state transition and socket access with disconnect() and publish() on
            // the transport strand, in the same way as connect().
            ::asio::post(self->_strand,
                [self, onMessage = std::move(onMessage), onSubscribed = std::move(onSubscribed)]() mutable {
                    if(self->_state.load() != State::Connecting || !self->_socket) {
                        return; // disconnected while connecting
                    }
                    self->_state.store(State::Connected);
                    self->_socket->send(Frame::make(self->_topic, Frame::REGIST));
                    self->_socket->receive(
                        [onMessage = std::move(onMessage), onSubscribed = std::move(onSubscribed)](const Bytes& raw) {
                            auto frame = Frame::parse(raw);
                            switch(frame._type) {
                                case Frame::ACK: // Subscribed
                                    onSubscribed();
                                    break;
                                case Frame::DATA:
                                    onMessage(frame.payload);
                                    break;
                                default:
                                    LogError << "undefined message type received";
                                    break;
                            }
                        },
                        [](const auto& ec) { LogError << "receive: " << ec; });
                    self->flushPending();
                });
        },
        [self](const auto& ec) {
            LogError << "connect: " << ec;
            ::asio::post(self->_strand, [self]() {
                if(self->_state.load() != State::Connecting) {
                    return;
                }
                self->_state.store(State::Disconnected);
                self->discardPending("connect failed");
            });
        });
}
} // namespace common::asio