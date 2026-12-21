#include "common/asio/AsyncTcp.hpp"
#include "common/asio/IOContext.hpp"

#include <asio/ip/tcp.hpp>
#include <asio/write.hpp>
#include <asio/connect.hpp>

#include <atomic>
#include <cstring>

namespace common::asio
{
namespace detail
{
class AsyncSocketImpl final : public AsyncTcpSocket
                            , public std::enable_shared_from_this<AsyncSocketImpl>
{
private :
    communication::Connection _conn;
    std::atomic<bool> _connected{false};
    // Set before the socket is closed in disconnect() so a completion
    // handler that runs afterwards can tell a deliberate shutdown from a
    // peer failure without racing _socket.is_open() against close().
    // On Windows a pending read cancelled by disconnect() can complete
    // with connection_aborted instead of operation_aborted.
    std::atomic<bool> _shutdown{false};
    ::asio::ip::tcp::socket _socket;

public :
    AsyncSocketImpl(const communication::Connection& conn) noexcept
        : _conn(conn), _socket(IOContext::get_instance()->get_context()) {}

    explicit AsyncSocketImpl(::asio::ip::tcp::socket socket) noexcept 
        : _socket(std::move(socket)) { _connected.store(true); }

    ~AsyncSocketImpl() noexcept
    {
        disconnect();
    }

public :
    auto connect(onConnect onConnectHandler, onError onErrorHandler /*= nullptr*/) -> void override
    {
        if(_connected.load()) 
        { 
            LogDebug << "AsyncSocket already connected";
            return; 
        }

        _shutdown.store(false);
        ::asio::ip::tcp::resolver resolver(IOContext::get_instance()->get_context());
        auto endpoint = resolver.resolve(_conn._address, std::to_string(_conn._port));

        // Strong capture: a connect is a one-shot operation, so the socket
        // must stay alive until its completion handler has run even if the
        // caller releases its shared_ptr right after connect().
        ::asio::async_connect(_socket, endpoint,
                              [self = shared_from_this(), onConnect = std::move(onConnectHandler), onError = std::move(onErrorHandler)]
                              (const auto& ec, [[maybe_unused]] const auto& endpoint) {
            if(!ec)
            {
                self->_connected.store(true);
                onConnect();
            }
            else 
            { 
                LogDebug << "Connect error: " << ec.message(); 
                if(onError) { onError(ErrorCode::CONNECTION_LOST); }
            }
        });
    }

    auto disconnect() -> void override
    {
        _shutdown.store(true);
        if(_socket.is_open()) { _socket.close(); }
        _connected.store(false);
    }

private :
    // Exact-read built from single async_read_some steps instead of the
    // composed asio::async_read: a composed operation would start the next
    // partial read through its reference to _socket without running our
    // handler, so it could touch a destroyed (or disconnected) socket.
    // Here every step goes through the weak_ptr/is_open guard first.
    template <typename Buffer, typename Handler>
    auto readExactly(std::shared_ptr<Buffer> buffer, std::size_t offset, Handler&& handler) -> void
    {
        _socket.async_read_some(
            ::asio::buffer(buffer->data() + offset, buffer->size() - offset),
            [weakSelf = weak_from_this(), buffer, offset,
             handler = std::forward<Handler>(handler)]
            (const auto& ec, std::size_t bytes) mutable {
                auto self = weakSelf.lock();
                if(!self || self->_shutdown.load() || !self->_socket.is_open()) { return; }

                if(ec) { handler(ec); return; }

                offset += bytes;
                if(offset >= buffer->size()) { handler(ec); }
                else { self->readExactly(buffer, offset, std::move(handler)); }
            });
    }

public :
    auto receive(onReceive onReceiveHandler, onError onErrorHandler /*= nullptr*/) -> void override
    {
        // Weak capture: the receive loop must not keep the socket alive.
        // Releasing the last shared_ptr destroys the socket, whose
        // destructor closes it and cancels the pending read; the handler
        // then finds the weak_ptr expired and returns without invoking
        // either callback. The header/payload buffers are shared_ptr-owned
        // by the handlers, so they outlive the socket object itself.
        auto header = std::make_shared<std::array<uint8_t, 4>>();
        readExactly(header, 0,
                    [weakSelf = weak_from_this(),
                     header,
                     onReceive = std::move(onReceiveHandler),
                     onError = std::move(onErrorHandler)] (const auto& ec) mutable
            {
                auto self = weakSelf.lock();
                if(!self || self->_shutdown.load() || !self->_socket.is_open()) { return; }

                if(ec)
                {
                    // disconnect() (or io_context stop) cancelling the read
                    // is a deliberate shutdown, not a receive failure.
                    if(ec == ::asio::error::operation_aborted)
                    {
                        LogDebug << "Receive loop stopped";
                        return;
                    }

                    LogDebug << "Receive error: " << ec.message();
                    ErrorCode::type cec(ErrorCode::RECEIVE_FAILURE);
                    if(ec == ::asio::error::eof || ec == ::asio::error::connection_reset)
                    {
                        cec = ErrorCode::CONNECTION_LOST;
                        self->disconnect();
                    }
                    if(onError) { onError(cec); }
                    return;
                }

                uint32_t payloadSize = 0;
                std::memcpy(&payloadSize, header->data(), sizeof(payloadSize));

                auto payload = std::make_shared<std::vector<uint8_t>>(payloadSize);
                if(payloadSize == 0)
                {
                    onReceive(*payload);
                    if(!self->_shutdown.load() && self->_socket.is_open())
                    {
                        self->receive(std::move(onReceive), std::move(onError));
                    }
                    return;
                }
                self->readExactly(payload, 0,
                                  [weakSelf, payload,
                                   onReceive = std::move(onReceive),
                                   onError = std::move(onError)]
                                  (const auto& ec) mutable {
                    auto self = weakSelf.lock();
                    if(!self || self->_shutdown.load() || !self->_socket.is_open()) { return; }

                    if(!ec)
                    {
                        onReceive(*payload);
                        // The callback may have disconnected (or released
                        // the last reference, in which case this local
                        // strong ref is the only one left and destruction
                        // follows on return). Only re-arm on an open socket.
                        if(!self->_shutdown.load() && self->_socket.is_open())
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
                        LogDebug << "Receive payload error: " << ec.message();
                        if(onError) { onError(ErrorCode::RECEIVE_FAILURE); }
                    }
                });
            }
        );
    }

    auto send(const std::vector<uint8_t>& data, onSend onSendHandler /*= nullptr*/, onError onErrorHandler /*= nullptr*/) -> void override
    {
        auto buffer = std::make_shared<std::vector<uint8_t>>(4 + data.size());
        const uint32_t payloadSize = static_cast<uint32_t>(data.size());
        std::memcpy(buffer->data(), &payloadSize, sizeof(payloadSize));
        std::memcpy(buffer->data() + 4, data.data(), data.size());

        ::asio::async_write(_socket, ::asio::buffer(*buffer),
                            [buffer, onSend = std::move(onSendHandler), onError = std::move(onErrorHandler)]
                            (const auto& ec, std::size_t bytes) {
            if(!ec)
            {
                if(onSend) { onSend(bytes); }
            }
            else
            {
                LogDebug << "Send error: " << ec.message();
                if(onError) { onError(ErrorCode::SEND_FAILURE); }
            }
        });
    }
};

class AsyncListenerImpl final : public AsyncTcpListener
                              , public std::enable_shared_from_this<AsyncListenerImpl>
{
private :
    const communication::Connection _conn;
    std::unique_ptr<::asio::ip::tcp::acceptor> _acceptor;

public :
    explicit AsyncListenerImpl(const communication::Connection& conn) noexcept : _conn(conn) {}
    ~AsyncListenerImpl() noexcept { stop(); }

public :
    auto listen(onAccept onAcceptHandler) noexcept -> void override
    {
        auto address = ::asio::ip::make_address(_conn._address);
        auto endpoint = ::asio::ip::tcp::endpoint(address, _conn._port);

        _acceptor = std::make_unique<::asio::ip::tcp::acceptor>(
            IOContext::get_instance()->get_context(), 
            endpoint);
        _acceptor->set_option(::asio::ip::tcp::acceptor::reuse_address(true));
        listening(std::move(onAcceptHandler));
    }

    auto stop() noexcept -> void override
    {
        if(_acceptor && _acceptor->is_open()) { _acceptor->close(); }
    }

private :
    auto listening(onAccept&& onAcceptHandler) noexcept -> void
    {
        // Weak capture: the accept loop must not keep the listener (and
        // therefore the bound port) alive after the owner releases it.
        // Releasing the last shared_ptr destroys the acceptor, cancelling
        // the pending accept; the handler then finds the weak_ptr expired.
        _acceptor->async_accept([weakSelf = weak_from_this(),
                                 handler = std::move(onAcceptHandler)](const auto& ec, auto endPoint) mutable {
            auto self = weakSelf.lock();
            if(!self) { return; }

            if(!ec)
            {
                auto client = std::make_shared<AsyncSocketImpl>(std::move(endPoint));
                handler(client);
                // The callback may have called stop() or released the
                // last reference; only re-arm while still accepting.
                if(self->_acceptor && self->_acceptor->is_open())
                {
                    self->listening(std::move(handler));
                }
            }
            else if(ec == ::asio::error::operation_aborted)
            {
                if(self->_acceptor && self->_acceptor->is_open())
                {
                    LogDebug << "Accept loop stopped: io_context stopped";
                }
                else { LogDebug << "Accept loop stopped: acceptor closed"; }
            }
            else
            {
                LogDebug << "Accept error:" << ec.message();
                if(self->_acceptor && self->_acceptor->is_open())
                {
                    self->listening(std::move(handler));
                }
            }
        });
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