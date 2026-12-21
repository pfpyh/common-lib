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

#include "common/asio/AsyncUdp.hpp"
#include "common/asio/IOContext.hpp"

#include <asio/ip/udp.hpp>

#include <atomic>

namespace common::asio
{
namespace detail
{
class AsyncUdpSocketImpl final : public AsyncUdpSocket
                               , public std::enable_shared_from_this<AsyncUdpSocketImpl>
{
private :
    // Receive buffer and sender endpoint live in a shared state so the
    // pending async_receive_from keeps them valid until its handler runs,
    // even when the socket object itself is destroyed first (see receive()).
    struct ReceiveState
    {
        explicit ReceiveState(size_t bufferMaxSize) : _buffer(bufferMaxSize) {}

        std::vector<uint8_t> _buffer;
        ::asio::ip::udp::endpoint _senderEndpoint;
    };

    communication::Connection _conn;
    ::asio::ip::udp::socket _socket;
    std::shared_ptr<ReceiveState> _receiveState;
    // Set before the socket is closed in close() so a queued receive
    // completion that runs afterwards is dropped instead of invoking
    // the callback, without racing _socket.is_open() against close().
    std::atomic<bool> _closed{false};

public :
    explicit AsyncUdpSocketImpl(const communication::Connection& conn,
                                size_t bufferMaxSize) noexcept
        : _conn(conn)
        , _socket(IOContext::get_instance()->get_context())
        , _receiveState(std::make_shared<ReceiveState>(bufferMaxSize)) {}

    ~AsyncUdpSocketImpl() noexcept { close(); }

public :
    auto open() noexcept -> void override
    {
        _closed.store(false);
        ::asio::ip::udp::endpoint local(::asio::ip::udp::v4(), _conn._port);
        _socket.open(local.protocol());
        _socket.set_option(::asio::ip::udp::socket::reuse_address(true));
        _socket.bind(local);
    }

    auto close() noexcept -> void override
    {
        _closed.store(true);
        if(_socket.is_open()) { _socket.close(); }
    }

    auto receive(onReceive onReceiveHandler, onError onErrorHandler /*= nullptr*/) noexcept -> void override
    {
        if(_closed.load() || !_socket.is_open())
        {
            LogDebug << "Receive loop not started: socket is not open";
            return;
        }

        // Weak capture: the receive loop must not keep the socket alive.
        // Releasing the last shared_ptr destroys the socket, whose
        // destructor closes it and cancels the pending receive; the
        // handler then finds the weak_ptr expired and returns without
        // invoking either callback. The buffer/endpoint state is held
        // strongly by the handler, so it outlives the socket object.
        _socket.async_receive_from(::asio::buffer(_receiveState->_buffer),
                                   _receiveState->_senderEndpoint,
            [weakSelf = weak_from_this(), state = _receiveState,
             onReceive = std::move(onReceiveHandler), onError = std::move(onErrorHandler)]
            (const auto& ec, std::size_t bytes) mutable {
                auto self = weakSelf.lock();
                if(!self || self->_closed.load()) { return; }

                if(!ec)
                {
                    std::vector<uint8_t> recvBuffer(state->_buffer.begin(),
                                                    state->_buffer.begin() + bytes);
                    onReceive(recvBuffer, state->_senderEndpoint);
                    // The callback may have closed the socket (or released
                    // the last reference); only re-arm while still open.
                    if(!self->_closed.load() && self->_socket.is_open())
                    {
                        self->receive(std::move(onReceive), std::move(onError));
                    }
                }
                else if(ec == ::asio::error::operation_aborted)
                {
                    LogDebug << "Receive loop stopped";
                }
                else
                {
                    LogDebug << "Receive error: " << ec.message();
                    if(onError) { onError(ec); }
                    if(!self->_closed.load() && self->_socket.is_open())
                    {
                        self->receive(std::move(onReceive), std::move(onError));
                    }
                }
        });
    }

    auto send(const communication::Connection& dest,
              const std::vector<uint8_t>& data,
              onSend onSendHandler /*= nullptr*/,
              onError onErrorHandler /*= nullptr*/ ) noexcept -> void override
    {
        auto buffer = std::make_shared<std::vector<uint8_t>>(data);
        ::asio::ip::udp::endpoint endpoint(::asio::ip::make_address(dest._address), dest._port);
        _socket.async_send_to(::asio::buffer(*buffer), endpoint,
            [buffer, onSend = std::move(onSendHandler), onError = std::move(onErrorHandler)]
            (const auto& ec, std::size_t bytes) {
                if(!ec) { if(onSend) { onSend(bytes); } }
                else
                {
                    LogDebug << "Send error: " << ec.message();
                    if(onError) { onError(ec); }
                }
        });
    }
};
} // namespace detail

auto AsyncUdpSocket::__create(const communication::Connection& conn,
                              size_t datagramMaxSize /*= 65507*/) noexcept -> std::shared_ptr<AsyncUdpSocket>
{
    return std::make_shared<detail::AsyncUdpSocketImpl>(conn, datagramMaxSize);
}
} // namespace common::asio