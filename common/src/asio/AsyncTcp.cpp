#include "common/asio/AsyncTcp.hpp"
#include "common/asio/IOContext.hpp"

#include <asio/bind_executor.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/post.hpp>
#include <asio/strand.hpp>
#include <asio/write.hpp>
#include <asio/connect.hpp>

#include <atomic>
#include <cstring>
#include <deque>
#include <exception>

namespace common::asio
{
namespace detail
{
// Thread-safety (COMMO-59): an asio socket/acceptor object is not safe for
// concurrent use from multiple threads, so every access to _socket /
// _acceptor -- initiation, is_open(), close(), and every completion
// handler -- is serialized on a per-object strand. Public methods may be
// called from any thread; they only set atomic flags and post to the
// strand. The exceptions are construction and listen()'s synchronous
// bind, which happen before any handler can run, and destruction, where
// the weak_ptr captures in the pending handlers guarantee no handler is
// touching the socket while the destructor closes it.
class AsyncSocketImpl final : public AsyncTcpSocket, public std::enable_shared_from_this<AsyncSocketImpl>
{
private:
    struct SendItem
    {
        std::shared_ptr<std::vector<uint8_t>> _buffer;
        onSend _onSend;
        onError _onError;
    };

    communication::Connection _conn;
    std::atomic<bool> _connected{false};
    // Set synchronously in disconnect(), before the close is posted to
    // the strand, so a completion handler that runs afterwards can tell
    // a deliberate shutdown from a peer failure. On Windows a pending
    // read cancelled by disconnect() can complete with
    // connection_aborted instead of operation_aborted.
    std::atomic<bool> _shutdown{false};
    ::asio::strand<::asio::io_context::executor_type> _strand;
    ::asio::ip::tcp::socket _socket;

    // Strand-only state (never touched off the strand).
    bool _connecting{false};
    // Send queue: async_write operations must not overlap on one socket,
    // otherwise concurrent send() calls interleave length-prefix frames.
    // At most one write is in flight; the rest wait here in post order.
    std::deque<SendItem> _sendQueue;
    bool _writeInProgress{false};

public:
    AsyncSocketImpl(const communication::Connection& conn) noexcept
            : _conn(conn), _strand(::asio::make_strand(IOContext::get_instance()->get_context())),
              _socket(IOContext::get_instance()->get_context())
    {}

    explicit AsyncSocketImpl(::asio::ip::tcp::socket socket) noexcept
            : _strand(::asio::make_strand(IOContext::get_instance()->get_context())), _socket(std::move(socket))
    {
        _connected.store(true);
    }

    ~AsyncSocketImpl() noexcept
    {
        // The posted close finds the weak_ptr expired and does nothing;
        // _socket's own destructor then closes the descriptor
        // synchronously, so releasing the last reference still ends the
        // connection immediately.
        disconnect();
    }

public:
    auto connect(onConnect onConnectHandler, onError onErrorHandler /*= nullptr*/) -> void override
    {
        if(_connected.load()) {
            LogDebug << "AsyncSocket already connected";
            return;
        }

        // Resolve on the caller thread (as before, including throwing on
        // a bad address); only the socket access moves to the strand.
        ::asio::ip::tcp::resolver resolver(IOContext::get_instance()->get_context());
        auto endpoint = resolver.resolve(_conn._address, std::to_string(_conn._port));

        // Strong capture: a connect is a one-shot operation, so the socket
        // must stay alive until its completion handler has run even if the
        // caller releases its shared_ptr right after connect().
        ::asio::post(_strand, [self = shared_from_this(), endpoint, onConnect = std::move(onConnectHandler),
                                  onError = std::move(onErrorHandler)]() mutable {
            if(self->_connected.load() || self->_connecting) {
                LogDebug << "AsyncSocket already connected";
                return;
            }
            self->_connecting = true;
            self->_shutdown.store(false);
            ::asio::async_connect(self->_socket, endpoint,
                ::asio::bind_executor(
                    self->_strand, [self, onConnect = std::move(onConnect), onError = std::move(onError)](
                                       const auto& ec, [[maybe_unused]] const auto& endpoint) {
                        self->_connecting = false;
                        if(!ec) {
                            self->_connected.store(true);
                            onConnect();
                        }
                        else {
                            LogDebug << "Connect error: " << ec.message();
                            if(onError) {
                                onError(ErrorCode::CONNECTION_LOST);
                            }
                        }
                    }));
        });
    }

    auto disconnect() -> void override
    {
        _shutdown.store(true);
        // Weak capture: disconnecting must not keep the socket alive.
        // The close itself runs on the strand, serialized against the
        // receive/send/connect handlers; if the object is destroyed
        // first, its destructor closes the descriptor instead.
        ::asio::post(_strand, [weakSelf = weak_from_this()]() {
            auto self = weakSelf.lock();
            if(!self) {
                return;
            }

            if(self->_socket.is_open()) {
                // close(ec): this handler also runs from the noexcept
                // destructor (through disconnect()), so a close error must
                // be logged instead of thrown. The error_code overload
                // returns the code as well; the condition uses that value.
                ::asio::error_code ec;
                if(self->_socket.close(ec)) {
                    LogError << "AsyncSocket disconnect close error: " << ec.message();
                }
            }
            self->_connected.store(false);

            // Sends that never started fail here; the in-flight write
            // (if any) completes with an error from the close above.
            auto queued = std::move(self->_sendQueue);
            self->_sendQueue.clear();
            for(auto& item : queued) {
                if(item._onError) {
                    item._onError(ErrorCode::SEND_FAILURE);
                }
            }
        });
    }

private:
    // Exact-read built from single async_read_some steps instead of the
    // composed asio::async_read: a composed operation would start the next
    // partial read through its reference to _socket without running our
    // handler, so it could touch a destroyed (or disconnected) socket.
    // Here every step goes through the weak_ptr/is_open guard first, on
    // the strand. Must be called on the strand.
    template <typename Buffer, typename Handler>
    auto readExactly(std::shared_ptr<Buffer> buffer, std::size_t offset, Handler&& handler) -> void
    {
        _socket.async_read_some(::asio::buffer(buffer->data() + offset, buffer->size() - offset),
            ::asio::bind_executor(
                _strand, [weakSelf = weak_from_this(), buffer, offset, handler = std::forward<Handler>(handler)](
                             const auto& ec, std::size_t bytes) mutable {
                    auto self = weakSelf.lock();
                    if(!self || self->_shutdown.load() || !self->_socket.is_open()) {
                        return;
                    }

                    if(ec) {
                        handler(ec);
                        return;
                    }

                    offset += bytes;
                    if(offset >= buffer->size()) {
                        handler(ec);
                    }
                    else {
                        self->readExactly(buffer, offset, std::move(handler));
                    }
                }));
    }

    // Starts the next queued write. Must be called on the strand.
    auto startWrite() -> void
    {
        if(_writeInProgress || _sendQueue.empty()) {
            return;
        }

        if(_shutdown.load() || !_socket.is_open()) {
            auto queued = std::move(_sendQueue);
            _sendQueue.clear();
            for(auto& item : queued) {
                if(item._onError) {
                    item._onError(ErrorCode::SEND_FAILURE);
                }
            }
            return;
        }

        _writeInProgress = true;
        auto item = std::move(_sendQueue.front());
        _sendQueue.pop_front();

        // Strong capture: the write keeps the socket alive until it
        // completes, so releasing the shared_ptr right after send()
        // cannot destroy the socket under the pending async_write.
        ::asio::async_write(_socket, ::asio::buffer(*item._buffer),
            ::asio::bind_executor(
                _strand, [self = shared_from_this(), buffer = item._buffer, onSend = std::move(item._onSend),
                             onError = std::move(item._onError)](const auto& ec, std::size_t bytes) {
                    self->_writeInProgress = false;
                    if(!ec) {
                        if(onSend) {
                            onSend(bytes);
                        }
                    }
                    else {
                        LogDebug << "Send error: " << ec.message();
                        if(onError) {
                            onError(ErrorCode::SEND_FAILURE);
                        }
                    }
                    self->startWrite();
                }));
    }

public:
    auto receive(onReceive onReceiveHandler, onError onErrorHandler /*= nullptr*/) -> void override
    {
        // Weak capture: the receive loop must not keep the socket alive.
        // Releasing the last shared_ptr destroys the socket, whose
        // destructor closes it and cancels the pending read; the handler
        // then finds the weak_ptr expired and returns without invoking
        // either callback. The header/payload buffers are shared_ptr-owned
        // by the handlers, so they outlive the socket object itself.
        ::asio::post(_strand, [weakSelf = weak_from_this(), onReceive = std::move(onReceiveHandler),
                                  onError = std::move(onErrorHandler)]() mutable {
            auto self = weakSelf.lock();
            if(!self || self->_shutdown.load() || !self->_socket.is_open()) {
                return;
            }
            self->receiveOnStrand(std::move(onReceive), std::move(onError));
        });
    }

private:
    // Must be called on the strand.
    auto receiveOnStrand(onReceive onReceiveHandler, onError onErrorHandler) -> void
    {
        auto header = std::make_shared<std::array<uint8_t, 4>>();
        readExactly(header, 0,
            [weakSelf = weak_from_this(), header, onReceive = std::move(onReceiveHandler),
                onError = std::move(onErrorHandler)](const auto& ec) mutable {
                auto self = weakSelf.lock();
                if(!self || self->_shutdown.load() || !self->_socket.is_open()) {
                    return;
                }

                if(ec) {
                    // disconnect() (or io_context stop) cancelling the read
                    // is a deliberate shutdown, not a receive failure.
                    if(ec == ::asio::error::operation_aborted) {
                        LogDebug << "Receive loop stopped";
                        return;
                    }

                    LogDebug << "Receive error: " << ec.message();
                    ErrorCode::type cec(ErrorCode::RECEIVE_FAILURE);
                    if(ec == ::asio::error::eof || ec == ::asio::error::connection_reset) {
                        cec = ErrorCode::CONNECTION_LOST;
                        self->disconnect();
                    }
                    if(onError) {
                        onError(cec);
                    }
                    return;
                }

                uint32_t payloadSize = 0;
                std::memcpy(&payloadSize, header->data(), sizeof(payloadSize));

                auto payload = std::make_shared<std::vector<uint8_t>>(payloadSize);
                if(payloadSize == 0) {
                    onReceive(*payload);
                    if(!self->_shutdown.load() && self->_socket.is_open()) {
                        self->receive(std::move(onReceive), std::move(onError));
                    }
                    return;
                }
                self->readExactly(payload, 0,
                    [weakSelf, payload, onReceive = std::move(onReceive), onError = std::move(onError)](
                        const auto& ec) mutable {
                        auto self = weakSelf.lock();
                        if(!self || self->_shutdown.load() || !self->_socket.is_open()) {
                            return;
                        }

                        if(!ec) {
                            onReceive(*payload);
                            // The callback may have disconnected (or released
                            // the last reference, in which case this local
                            // strong ref is the only one left and destruction
                            // follows on return). Only re-arm on an open socket.
                            if(!self->_shutdown.load() && self->_socket.is_open()) {
                                self->receive(std::move(onReceive), std::move(onError));
                            }
                        }
                        else if(ec == ::asio::error::operation_aborted) {
                            LogDebug << "Receive loop stopped";
                        }
                        else {
                            LogDebug << "Receive payload error: " << ec.message();
                            if(onError) {
                                onError(ErrorCode::RECEIVE_FAILURE);
                            }
                        }
                    });
            });
    }

public:
    auto send(const std::vector<uint8_t>& data, onSend onSendHandler /*= nullptr*/,
        onError onErrorHandler /*= nullptr*/) -> void override
    {
        auto buffer = std::make_shared<std::vector<uint8_t>>(4 + data.size());
        const uint32_t payloadSize = static_cast<uint32_t>(data.size());
        std::memcpy(buffer->data(), &payloadSize, sizeof(payloadSize));
        std::memcpy(buffer->data() + 4, data.data(), data.size());

        // Strong capture until the item is queued (see startWrite()).
        ::asio::post(_strand, [self = shared_from_this(), buffer, onSend = std::move(onSendHandler),
                                  onError = std::move(onErrorHandler)]() mutable {
            if(self->_shutdown.load() || !self->_socket.is_open()) {
                LogDebug << "Send error: socket is not open";
                if(onError) {
                    onError(ErrorCode::SEND_FAILURE);
                }
                return;
            }
            self->_sendQueue.push_back(SendItem{buffer, std::move(onSend), std::move(onError)});
            self->startWrite();
        });
    }
};

class AsyncListenerImpl final : public AsyncTcpListener, public std::enable_shared_from_this<AsyncListenerImpl>
{
private:
    const communication::Connection _conn;
    ::asio::strand<::asio::io_context::executor_type> _strand;
    std::unique_ptr<::asio::ip::tcp::acceptor> _acceptor;
    // Set synchronously in stop(), before the close is posted, so the
    // accept handler does not re-arm in the meantime. _generation lets a
    // listen() after stop() invalidate the still-queued close, which
    // would otherwise close the new acceptor.
    std::atomic<bool> _stopped{false};
    std::atomic<uint64_t> _generation{0};

public:
    explicit AsyncListenerImpl(const communication::Connection& conn) noexcept
            : _conn(conn), _strand(::asio::make_strand(IOContext::get_instance()->get_context()))
    {}
    ~AsyncListenerImpl() noexcept
    {
        stop();
    }

public:
    auto listen(onAccept onAcceptHandler) noexcept -> void override
    {
        // listen() is noexcept: ordinary failures come back through ec and
        // are logged with LogError, leaving the listener not accepting. The
        // catch-all guards against exceptions asio can still raise
        // internally (for example from the reactor), so nothing escapes and
        // calls std::terminate.
        try {
            ::asio::error_code ec;
            const auto address = ::asio::ip::make_address(_conn._address, ec);
            if(ec) {
                LogError << "AsyncTcp listen failed: invalid address '" << _conn._address << "': " << ec.message();
                _acceptor.reset();
                return;
            }
            const auto endpoint = ::asio::ip::tcp::endpoint(address, static_cast<::asio::ip::port_type>(_conn._port));

            // Bind synchronously on the caller thread so the port accepts
            // (or refuses) connections as soon as listen() returns. No
            // handler can be running yet, so this does not race the strand;
            // listen() must not be called concurrently with stop().
            _generation.fetch_add(1);
            _stopped.store(false);

            // Same steps as the throwing acceptor(context, endpoint)
            // constructor (reuse_address is enabled before bind), but with
            // the error_code overloads, which return the error code and also
            // set ec. The || chain stops at the first failing step.
            auto acceptor = std::make_unique<::asio::ip::tcp::acceptor>(IOContext::get_instance()->get_context());
            const bool failed =
                static_cast<bool>(acceptor->open(endpoint.protocol(), ec)) ||
                static_cast<bool>(acceptor->set_option(::asio::ip::tcp::acceptor::reuse_address(true), ec)) ||
                static_cast<bool>(acceptor->bind(endpoint, ec)) ||
                static_cast<bool>(acceptor->listen(::asio::socket_base::max_listen_connections, ec));
            if(failed) {
                LogError << "AsyncTcp listen failed on " << _conn._address << ':' << _conn._port << ": "
                         << ec.message();
                _acceptor.reset();
                return;
            }
            _acceptor = std::move(acceptor);
            listening(std::move(onAcceptHandler));
        }
        catch(const std::exception& e) {
            LogError << "AsyncTcp listen failed on " << _conn._address << ':' << _conn._port << ": " << e.what();
            _acceptor.reset();
        }
        catch(...) {
            LogError << "AsyncTcp listen failed on " << _conn._address << ':' << _conn._port << ": unknown exception";
            _acceptor.reset();
        }
    }

    auto stop() noexcept -> void override
    {
        _stopped.store(true);
        const auto generation = _generation.load();
        // Weak capture: stopping must not keep the listener alive. The
        // close runs on the strand, serialized against the accept
        // handler's is_open() check; if the object is destroyed first,
        // the acceptor's destructor closes the port instead.
        ::asio::post(_strand, [weakSelf = weak_from_this(), generation]() {
            auto self = weakSelf.lock();
            if(!self || generation != self->_generation.load()) {
                return;
            }
            if(self->_acceptor && self->_acceptor->is_open()) {
                // close(ec): stop() is noexcept and also runs from the
                // noexcept destructor, so a close error is logged.
                ::asio::error_code ec;
                if(self->_acceptor->close(ec)) {
                    LogError << "AsyncTcp acceptor close error: " << ec.message();
                }
            }
        });
    }

private:
    // Initiation from listen() (caller thread, before any handler) and
    // re-arming from the accept handler (strand) are the only callers.
    auto listening(onAccept&& onAcceptHandler) noexcept -> void
    {
        // Weak capture: the accept loop must not keep the listener (and
        // therefore the bound port) alive after the owner releases it.
        // Releasing the last shared_ptr destroys the acceptor, cancelling
        // the pending accept; the handler then finds the weak_ptr expired.
        _acceptor->async_accept(::asio::bind_executor(_strand,
            [weakSelf = weak_from_this(), handler = std::move(onAcceptHandler)](const auto& ec, auto endPoint) mutable {
                auto self = weakSelf.lock();
                if(!self) {
                    return;
                }

                if(!ec) {
                    auto client = std::make_shared<AsyncSocketImpl>(std::move(endPoint));
                    handler(client);
                    // The callback may have called stop() or released the
                    // last reference; only re-arm while still accepting.
                    if(!self->_stopped.load() && self->_acceptor && self->_acceptor->is_open()) {
                        self->listening(std::move(handler));
                    }
                }
                else if(ec == ::asio::error::operation_aborted) {
                    if(self->_acceptor && self->_acceptor->is_open()) {
                        LogDebug << "Accept loop stopped: io_context stopped";
                    }
                    else {
                        LogDebug << "Accept loop stopped: acceptor closed";
                    }
                }
                else {
                    LogDebug << "Accept error:" << ec.message();
                    if(!self->_stopped.load() && self->_acceptor && self->_acceptor->is_open()) {
                        self->listening(std::move(handler));
                    }
                }
            }));
    }
};
} // namespace detail

auto AsyncTcpSocket::__create(const communication::Connection& conn) noexcept -> std::shared_ptr<AsyncTcpSocket>
{
    return std::make_shared<detail::AsyncSocketImpl>(conn);
}

auto AsyncTcpListener::__create(const communication::Connection& conn) noexcept -> std::shared_ptr<AsyncTcpListener>
{
    return std::make_shared<detail::AsyncListenerImpl>(conn);
}
} // namespace common::asio
