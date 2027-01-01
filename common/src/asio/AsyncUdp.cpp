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

#include <asio/bind_executor.hpp>
#include <asio/ip/udp.hpp>
#include <asio/post.hpp>
#include <asio/strand.hpp>

#include <atomic>
#include <cstddef>
#include <exception>
#include <thread>

namespace common::asio
{
namespace detail
{
// Thread-safety (COMMO-59): same strand discipline as AsyncTcp -- every
// access to _socket after open() (initiation, is_open(), close(), and
// every completion handler) is serialized on a per-object strand, so
// public methods may be called from any thread. open() binds on the
// strand and waits for completion on the caller thread, so the port
// is bound as soon as open() returns and a preceding close() cannot
// race the re-bind; a bind failure is logged and leaves the socket
// closed (open() is noexcept). Destruction closes the
// descriptor synchronously (pending handlers hold only weak_ptrs).
class AsyncUdpSocketImpl final : public AsyncUdpSocket, public std::enable_shared_from_this<AsyncUdpSocketImpl>
{
private:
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
    ::asio::strand<::asio::io_context::executor_type> _strand;
    ::asio::ip::udp::socket _socket;
    std::shared_ptr<ReceiveState> _receiveState;
    // Set synchronously in close(), before the close is posted to the
    // strand, so a queued receive completion that runs afterwards is
    // dropped instead of invoking the callback. _generation lets an
    // open() after close() invalidate the still-queued close, which
    // would otherwise close the re-bound socket.
    std::atomic<bool> _closed{false};
    std::atomic<uint64_t> _generation{0};

public:
    explicit AsyncUdpSocketImpl(const communication::Connection& conn, size_t bufferMaxSize) noexcept
            : _conn(conn), _strand(::asio::make_strand(IOContext::get_instance()->get_context())),
              _socket(IOContext::get_instance()->get_context()),
              _receiveState(std::make_shared<ReceiveState>(bufferMaxSize))
    {}

    ~AsyncUdpSocketImpl() noexcept
    {
        close();
    }

public:
    auto open() noexcept -> void override
    {
        // Bind on the strand so a close() posted just before cannot race
        // or undo the re-bind, but wait for it on the caller thread so
        // the port is bound when open() returns (a peer may send
        // immediately). open() is noexcept: every socket call uses the
        // error_code overload, a failure is logged with LogError and the
        // socket is left closed, and the catch-all guards against
        // exceptions asio can still raise internally so nothing escapes and
        // calls std::terminate.
        // From an io thread waiting could deadlock the strand, so the
        // bind is only posted there; same-object ordering is preserved.
        // Before IOContext::run() no handler can run, so bind directly.
        auto closeAfterFailure = [this]() {
            if(_socket.is_open()) {
                ::asio::error_code closeEc;
                if(_socket.close(closeEc)) {
                    LogDebug << "AsyncUdp open failed: socket close error: " << closeEc.message();
                }
            }
            _closed.store(true);
        };

        auto bind = [this, closeAfterFailure]() {
            try {
                _generation.fetch_add(1);
                const ::asio::ip::udp::endpoint local(
                    ::asio::ip::udp::v4(), static_cast<::asio::ip::port_type>(_conn._port));
                // The error_code overloads return the error code and also set
                // ec; the || chain stops at the first failing step.
                ::asio::error_code ec;
                const bool failed =
                    static_cast<bool>(_socket.open(local.protocol(), ec)) ||
                    static_cast<bool>(_socket.set_option(::asio::ip::udp::socket::reuse_address(true), ec)) ||
                    static_cast<bool>(_socket.bind(local, ec));
                if(failed) {
                    LogError << "AsyncUdp open failed on port " << _conn._port << ": " << ec.message();
                    closeAfterFailure();
                    return;
                }
                _closed.store(false);
            }
            catch(const std::exception& e) {
                LogError << "AsyncUdp open failed on port " << _conn._port << ": " << e.what();
                closeAfterFailure();
            }
            catch(...) {
                LogError << "AsyncUdp open failed on port " << _conn._port << ": unknown exception";
                closeAfterFailure();
            }
        };

        try {
            auto ioContext = IOContext::get_instance();
            if(!ioContext->running()) {
                bind();
                return;
            }
            if(IOContext::is_io_thread()) {
                ::asio::post(_strand, [weakSelf = weak_from_this(), bind]() {
                    if(auto self = weakSelf.lock()) {
                        bind();
                    }
                });
                return;
            }
            // Wait for the strand to run bind() without a std::future:
            // future.get() can rethrow, and open() must not throw.
            auto done = std::make_shared<std::atomic<bool>>(false);
            ::asio::post(_strand, [self = shared_from_this(), bind, done]() {
                bind();
                done->store(true, std::memory_order_release);
            });
            while(!done->load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
        }
        catch(const std::exception& e) {
            LogError << "AsyncUdp open failed on port " << _conn._port << ": " << e.what();
            closeAfterFailure();
        }
        catch(...) {
            LogError << "AsyncUdp open failed on port " << _conn._port << ": unknown exception";
            closeAfterFailure();
        }
    }

    auto close() noexcept -> void override
    {
        _closed.store(true);
        const auto generation = _generation.load();
        // Weak capture: closing must not keep the socket alive. The
        // close runs on the strand, serialized against the receive
        // handler; if the object is destroyed first, the socket's
        // destructor closes the descriptor instead.
        ::asio::post(_strand, [weakSelf = weak_from_this(), generation]() {
            auto self = weakSelf.lock();
            if(!self || generation != self->_generation.load()) {
                return;
            }
            if(self->_socket.is_open()) {
                // close(ec): close() is noexcept and also runs from the
                // noexcept destructor, so a close error is logged.
                ::asio::error_code ec;
                if(self->_socket.close(ec)) {
                    LogError << "AsyncUdp socket close error: " << ec.message();
                }
            }
        });
    }

    auto receive(onReceive onReceiveHandler, onError onErrorHandler /*= nullptr*/) noexcept -> void override
    {
        // Weak capture: the receive loop must not keep the socket alive.
        // Releasing the last shared_ptr destroys the socket, whose
        // destructor closes it and cancels the pending receive; the
        // handler then finds the weak_ptr expired and returns without
        // invoking either callback. The buffer/endpoint state is held
        // strongly by the handler, so it outlives the socket object.
        ::asio::post(_strand, [weakSelf = weak_from_this(), onReceive = std::move(onReceiveHandler),
                                  onError = std::move(onErrorHandler)]() mutable {
            auto self = weakSelf.lock();
            if(!self) {
                return;
            }
            if(self->_closed.load() || !self->_socket.is_open()) {
                LogDebug << "Receive loop not started: socket is not open";
                return;
            }
            self->receiveOnStrand(std::move(onReceive), std::move(onError));
        });
    }

private:
    // Must be called on the strand.
    auto receiveOnStrand(onReceive onReceiveHandler, onError onErrorHandler) -> void
    {
        _socket.async_receive_from(::asio::buffer(_receiveState->_buffer), _receiveState->_senderEndpoint,
            ::asio::bind_executor(
                _strand, [weakSelf = weak_from_this(), state = _receiveState, onReceive = std::move(onReceiveHandler),
                             onError = std::move(onErrorHandler)](const auto& ec, std::size_t bytes) mutable {
                    auto self = weakSelf.lock();
                    if(!self || self->_closed.load()) {
                        return;
                    }

                    if(!ec) {
                        std::vector<uint8_t> recvBuffer(
                            state->_buffer.begin(), state->_buffer.begin() + static_cast<std::ptrdiff_t>(bytes));
                        onReceive(recvBuffer, state->_senderEndpoint);
                        // The callback may have closed the socket (or released
                        // the last reference); only re-arm while still open.
                        if(!self->_closed.load() && self->_socket.is_open()) {
                            self->receive(std::move(onReceive), std::move(onError));
                        }
                    }
                    else if(ec == ::asio::error::operation_aborted) {
                        LogDebug << "Receive loop stopped";
                    }
                    else {
                        LogDebug << "Receive error: " << ec.message();
                        if(onError) {
                            onError(ec);
                        }
                        if(!self->_closed.load() && self->_socket.is_open()) {
                            self->receive(std::move(onReceive), std::move(onError));
                        }
                    }
                }));
    }

public:
    auto send(const communication::Connection& dest, const std::vector<uint8_t>& data,
        onSend onSendHandler /*= nullptr*/, onError onErrorHandler /*= nullptr*/) noexcept -> void override
    {
        auto buffer = std::make_shared<std::vector<uint8_t>>(data);
        ::asio::ip::udp::endpoint endpoint(
            ::asio::ip::make_address(dest._address), static_cast<::asio::ip::port_type>(dest._port));

        // Strong capture: the send keeps the socket alive until it
        // completes, so releasing the shared_ptr right after send()
        // cannot destroy the socket under the pending async_send_to.
        // Datagrams need no send queue: each async_send_to is atomic,
        // and the strand serializes their initiation.
        ::asio::post(_strand, [self = shared_from_this(), buffer, endpoint, onSend = std::move(onSendHandler),
                                  onError = std::move(onErrorHandler)]() mutable {
            if(self->_closed.load() || !self->_socket.is_open()) {
                LogDebug << "Send error: socket is not open";
                if(onError) {
                    onError(::asio::error::bad_descriptor);
                }
                return;
            }
            self->_socket.async_send_to(::asio::buffer(*buffer), endpoint,
                ::asio::bind_executor(
                    self->_strand, [self, buffer, onSend = std::move(onSend), onError = std::move(onError)](
                                       const auto& ec, std::size_t bytes) {
                        if(!ec) {
                            if(onSend) {
                                onSend(bytes);
                            }
                        }
                        else {
                            LogDebug << "Send error: " << ec.message();
                            if(onError) {
                                onError(ec);
                            }
                        }
                    }));
        });
    }
};
} // namespace detail

auto AsyncUdpSocket::__create(const communication::Connection& conn, size_t datagramMaxSize /*= 65507*/) noexcept
    -> std::shared_ptr<AsyncUdpSocket>
{
    return std::make_shared<detail::AsyncUdpSocketImpl>(conn, datagramMaxSize);
}
} // namespace common::asio
