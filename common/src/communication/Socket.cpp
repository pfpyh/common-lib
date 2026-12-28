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

#include "common/communication/Socket.hpp"
#include "common/Exception.hpp"

#include <chrono>
#include <climits>
#include <string>

#if defined(WIN32)
    #include <winsock2.h>
    #include <ws2tcpip.h>
    #pragma comment(lib, "ws2_32.lib")
#elif defined(LINUX)
    #include <unistd.h>
    #include <poll.h>
    #include <sys/socket.h>
    #include <sys/types.h>
    #include <netinet/in.h>
    #include <arpa/inet.h>
    #include <cerrno>
    #include <cstring>
#endif

namespace common::communication
{
namespace detail
{
namespace
{
// Windows INVALID_SOCKET also converts to this value.
constexpr int32_t INVALID_FD = -1;

auto last_error() noexcept -> int32_t
{
#if defined(WIN32)
    return WSAGetLastError();
#else
    return errno;
#endif
}

auto is_interrupted(const int32_t errNo) noexcept -> bool
{
#if defined(WIN32)
    return errNo == WSAEINTR;
#else
    return errNo == EINTR;
#endif
}

auto error_message(const int32_t errNo) -> std::string
{
#if defined(WIN32)
    char buffer[256] = {};
    DWORD length = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
        static_cast<DWORD>(errNo), 0, buffer, static_cast<DWORD>(sizeof(buffer)), nullptr);
    while(length > 0 && (buffer[length - 1] == '\r' || buffer[length - 1] == '\n' || buffer[length - 1] == ' ')) {
        --length;
    }
    if(length == 0) {
        return std::string("error code ") + std::to_string(errNo);
    }
    return std::string(buffer, length);
#elif defined(LINUX)
    char buffer[128] = {};
    #if defined(_GNU_SOURCE)
    return std::string(strerror_r(errNo, buffer, sizeof(buffer)));
    #else
    if(strerror_r(errNo, buffer, sizeof(buffer)) != 0) {
        return std::string("unknown error");
    }
    return std::string(buffer);
    #endif
#else
    return std::to_string(errNo);
#endif
}

[[noreturn]] auto throw_error(const std::string& what, const int32_t errNo) -> void
{
    throw CommunicationException(what + ": " + error_message(errNo));
}

#if defined(WIN32)
// recv()/send() take an int length.
auto to_length(const size_t size) noexcept -> int
{
    return size > static_cast<size_t>(INT_MAX) ? INT_MAX : static_cast<int>(size);
}
#endif

// Returns false if nothing became readable within the timeout.
auto wait_readable(const int32_t fd, const uint32_t millisecond) -> bool
{
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::milliseconds(millisecond);

    while(true) {
        const auto now = Clock::now();
        const auto remain = now < deadline ? std::chrono::ceil<std::chrono::milliseconds>(deadline - now).count() : 0;

#if defined(WIN32)
        fd_set readFd;
        FD_ZERO(&readFd);
        FD_SET(static_cast<SOCKET>(fd), &readFd);

        timeval val;
        val.tv_sec = static_cast<long>(remain / 1000);
        val.tv_usec = static_cast<long>((remain % 1000) * 1000);

        const int result = ::select(0, &readFd, nullptr, nullptr, &val);
#elif defined(LINUX)
        // poll() instead of select(): no FD_SETSIZE limit on the fd value.
        pollfd pollFd{fd, POLLIN, 0};
        const int result = ::poll(&pollFd, 1, remain > INT_MAX ? INT_MAX : static_cast<int>(remain));
#endif

        if(result > 0) {
            return true;
        }
        if(result < 0) {
            const int32_t errNo = last_error();
            if(!is_interrupted(errNo)) {
                throw_error("Socket wait error", errNo);
            }
        }
        if(Clock::now() >= deadline) {
            return false;
        }
    }
}

auto close_fd(const int32_t fd) noexcept -> void
{
#if defined(WIN32)
    closesocket(static_cast<SOCKET>(fd));
#elif defined(LINUX)
    ::close(fd);
#endif
}

auto parse_address(const std::string& address, in_addr& out) noexcept -> bool
{
    return inet_pton(AF_INET, address.c_str(), &out) == 1;
}
} // namespace

class DetailSocket : public Socket
{
private:
    int32_t _fd = INVALID_FD;   // server's fd
    int32_t _conn = INVALID_FD; // if server, client's fd. otherwise server's fd
    int32_t _port = -1;
    std::string _address;
#if defined(WIN32)
    bool _wsaStarted = false;
#endif

protected:
    auto get_socket() noexcept -> int32_t override
    {
        return _fd;
    }
    auto get_conn() const -> int32_t
    {
        return _conn;
    }
    auto set_conn(int32_t conn) -> void
    {
        _conn = conn;
    }
    auto get_port() const -> int32_t
    {
        return _port;
    }
    auto get_address() const -> const std::string&
    {
        return _address;
    }
    auto require_conn() const -> void
    {
        if(_conn == INVALID_FD) {
            throw CommunicationException("Socket error: not connected");
        }
    }

public:
    auto prepare(const std::string& address, const int32_t port) -> void override
    {
        // Release what a previous prepare() acquired.
        close();

        _address = address;
        _port = port;

#if defined(WIN32)
        WSADATA wsaData;
        const int result = WSAStartup(MAKEWORD(2, 2), &wsaData);
        if(result != 0) {
            throw_error("Socket WSAStartup error", result);
        }
        _wsaStarted = true;
#endif

        _fd = static_cast<int32_t>(socket(AF_INET, SOCK_STREAM, 0));
        if(_fd < 0) {
            const int32_t errNo = last_error();
            close();
            throw_error("Socket create error", errNo);
        }
    }

    auto close() -> void override
    {
        if(_conn != INVALID_FD && _conn != _fd) {
            close_fd(_conn);
        }
        _conn = INVALID_FD;

        if(_fd != INVALID_FD) {
            close_fd(_fd);
            _fd = INVALID_FD;
        }

#if defined(WIN32)
        if(_wsaStarted) {
            WSACleanup();
            _wsaStarted = false;
        }
#endif
    }

    auto read(void* buffer, const size_t size) -> size_t override
    {
        require_conn();
        if(size == 0) {
            return 0;
        }

        while(true) {
#if defined(WIN32)
            const int result = ::recv(static_cast<SOCKET>(_conn), static_cast<char*>(buffer), to_length(size), 0);
#elif defined(LINUX)
            const ssize_t result = ::recv(_conn, buffer, size, 0);
#endif
            if(result > 0) {
                return static_cast<size_t>(result);
            }
            if(result == 0) {
                throw CommunicationException("Socket read error: connection closed by peer");
            }

            const int32_t errNo = last_error();
            if(!is_interrupted(errNo)) {
                throw_error("Socket read error", errNo);
            }
        }
    }

    auto read(char* buffer, const size_t size) -> size_t override
    {
        return read(reinterpret_cast<void*>(buffer), size);
    }

    auto read(void* buffer, const size_t size, const uint32_t millisecond) -> size_t override
    {
        require_conn();
        if(!wait_readable(_conn, millisecond)) {
            return 0;
        }
        return read(buffer, size);
    }

    auto read(char* buffer, const size_t size, const uint32_t millisecond) -> size_t override
    {
        return read(reinterpret_cast<void*>(buffer), size, millisecond);
    }

    auto send(void* buffer, const size_t size) -> void override
    {
        require_conn();

        const char* data = static_cast<const char*>(buffer);
        size_t sentSize = 0;
        while(sentSize < size) {
#if defined(WIN32)
            const int result = ::send(static_cast<SOCKET>(_conn), data + sentSize, to_length(size - sentSize), 0);
#elif defined(LINUX)
            // MSG_NOSIGNAL: report a closed peer as EPIPE instead of raising SIGPIPE.
            const ssize_t result = ::send(_conn, data + sentSize, size - sentSize, MSG_NOSIGNAL);
#endif
            if(result < 0) {
                const int32_t errNo = last_error();
                if(is_interrupted(errNo)) {
                    continue;
                }
                throw_error("Socket send error", errNo);
            }
            sentSize += static_cast<size_t>(result);
        }
    }

    auto send(const char* buffer, const size_t size) -> void override
    {
        send(reinterpret_cast<void*>(const_cast<char*>(buffer)), size);
    }
};

class Server final : public DetailSocket
{
public:
    ~Server() final = default;

public:
    auto open() -> void override
    {
        sockaddr_in addrIn{};
        addrIn.sin_family = AF_INET;
        addrIn.sin_port = htons(static_cast<uint16_t>(get_port()));

        if(get_address().empty()) {
            addrIn.sin_addr.s_addr = htonl(INADDR_ANY);
        }
        else if(!parse_address(get_address(), addrIn.sin_addr)) {
            close();
            throw CommunicationException("Server address error: invalid IPv4 address '" + get_address() + "'");
        }

#if defined(LINUX)
        int32_t opt = 1;
        if(::setsockopt(get_socket(), SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
            fail("Socket setsockopt error");
        }
#endif

        if(::bind(get_socket(), reinterpret_cast<sockaddr*>(&addrIn), sizeof(addrIn)) < 0) {
            fail("Server bind error");
        }

        if(::listen(get_socket(), SOMAXCONN) < 0) {
            fail("Server listen error");
        }

        while(true) {
            const auto conn = static_cast<int32_t>(::accept(get_socket(), nullptr, nullptr));
            if(conn >= 0) {
                set_conn(conn);
                return;
            }

            const int32_t errNo = last_error();
            if(!is_interrupted(errNo)) {
                close();
                throw_error("Server accept error", errNo);
            }
        }
    }

private:
    [[noreturn]] auto fail(const char* what) -> void
    {
        const int32_t errNo = last_error();
        close();
        throw_error(what, errNo);
    }
};

class Client final : public DetailSocket
{
public:
    ~Client() = default;

public:
    auto open() -> void override
    {
        sockaddr_in addrIn{};
        addrIn.sin_family = AF_INET;
        addrIn.sin_port = htons(static_cast<uint16_t>(get_port()));

        if(!parse_address(get_address(), addrIn.sin_addr)) {
            close();
            throw CommunicationException("Client address error: invalid IPv4 address '" + get_address() + "'");
        }

        if(connect(get_socket(), reinterpret_cast<sockaddr*>(&addrIn), sizeof(addrIn)) < 0) {
            const int32_t errNo = last_error();
            close();
            throw_error("Client connect error", errNo);
        }
        set_conn(get_socket());
    }
};
} // namespace detail

auto Socket::__create(SocketType::type socketType) -> std::shared_ptr<Socket>
{
    return socketType == SocketType::SERVER ? std::shared_ptr<Socket>(new detail::Server(),
                                                  [](detail::Server* obj) {
                                                      obj->close();
                                                      delete obj;
                                                  })
                                            : std::shared_ptr<Socket>(new detail::Client(), [](detail::Client* obj) {
                                                  obj->close();
                                                  delete obj;
                                              });
};
} // namespace common::communication
