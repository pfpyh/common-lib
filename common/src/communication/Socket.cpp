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
#include <cstring>
#include <string>

#if defined(WIN32)
    #include <winsock2.h>
    #include <ws2tcpip.h>
    #pragma comment(lib, "ws2_32.lib")
#elif defined(LINUX)
    #include <unistd.h>
    #include <sys/socket.h>
    #include <sys/select.h>
    #include <netinet/in.h>
    #include <arpa/inet.h>
    #include <cerrno>
#endif

namespace common::communication
{
namespace detail
{
namespace
{
auto error_message(const int32_t errNo) noexcept -> std::string
{
#if defined(WIN32)
    char buffer[128] = {};
    strerror_s(buffer, sizeof(buffer), errNo);
    return std::string(buffer);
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
    return std::string();
#endif
}
} // namespace

class DetailSocket : public Socket
{
private:
    int32_t _fd = -1;   // server's fd
    int32_t _conn = -1; // if server, client's fd. otherwise server's fd
    int32_t _port = -1;
    std::string _address;

protected:
    auto get_socket() noexcept -> int32_t override
    {
        return _fd;
    }
    auto set_socket(int32_t fd) -> void
    {
        _fd = fd;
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
    auto set_port(int32_t port) -> void
    {
        _port = port;
    }
    auto get_address() const -> const std::string&
    {
        return _address;
    }
    auto set_address(const std::string& address) -> void
    {
        _address = address;
    }

public:
    auto prepare(const std::string& address, const int32_t port) -> void override
    {
        set_address(address);
        set_port(port);

#if defined(WIN32)
        WSADATA wsaData;
        if(WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
            throw CommunicationException();
        }
#endif

        set_socket(static_cast<int32_t>(socket(AF_INET, SOCK_STREAM, 0)));
        if(get_socket() == 0) {
            const int32_t errNo = errno;
            std::string what("Socket error:");
            what += error_message(errNo);
            close();
            throw CommunicationException();
        }
    }

    auto close() -> void override
    {
#if defined(WIN32)
        closesocket(get_socket());
        WSACleanup();
#elif defined(LINUX)
        ::close(get_socket());
#endif
    }

    auto read(void* buffer, const size_t size) -> size_t override
    {
        size_t readSize = 0;
#if defined(WIN32)
        if((readSize = recv(get_conn(), reinterpret_cast<char*>(buffer), static_cast<int>(size), 0)) == 0) {
            const int32_t errNo = errno;
            std::string what("Socket error:");
            what += error_message(errNo);
            throw CommunicationException(what);
        }
#elif defined(LINUX)
        ssize_t readResult = 0;
        do {
            readResult = ::read(get_conn(), buffer, size);
        } while(readResult < 0 && errno == EINTR);
        if(readResult <= 0) {
            const int32_t errNo = errno;
            std::string what("Socket error:");
            what += error_message(errNo);
            throw CommunicationException(what);
        }
        readSize = static_cast<size_t>(readResult);
#endif
        return readSize;
    }

    auto read(char* buffer, const size_t size) -> size_t override
    {
        return read(reinterpret_cast<void*>(buffer), size);
    }

    auto read([[maybe_unused]] void* buffer, [[maybe_unused]] const size_t size,
        [[maybe_unused]] const uint32_t millisecond) -> size_t override
    {
#if defined(WIN32)
        // Windows branch is kept as a stub: it returns 0 immediately without waiting or reading.
        // Linux waits up to millisecond and returns the number of bytes read (0 on timeout).
        return 0;
#elif defined(LINUX)
        if(get_conn() < 0) {
            throw CommunicationException("Socket error: not connected");
        }

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(millisecond);
        while(true) {
            const auto now = std::chrono::steady_clock::now();
            const auto remain =
                now < deadline ? std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count() : 0;
            // select() rejects tv_usec >= 1000000 with EINVAL, so split the timeout into seconds and microseconds.
            struct timeval val;
            val.tv_sec = static_cast<time_t>(remain / 1000);
            val.tv_usec = static_cast<suseconds_t>((remain % 1000) * 1000);

            fd_set readFd;
            FD_ZERO(&readFd);
            FD_SET(get_conn(), &readFd);
            const int result = ::select(get_conn() + 1, &readFd, NULL, NULL, &val);
            if(result < 0) {
                if(errno == EINTR) {
                    continue;
                }
                const int32_t errNo = errno;
                std::string what("Socket select error:");
                what += error_message(errNo);
                throw CommunicationException(what);
            }
            if(result == 0) {
                return 0;
            }
            if(FD_ISSET(get_conn(), &readFd)) {
                return read(buffer, size);
            }
            return 0;
        }
#else
        return 0;
#endif
    }

    auto read(char* buffer, const size_t size, const uint32_t millisecond) -> size_t override
    {
        return read(reinterpret_cast<void*>(buffer), size, millisecond);
    }

    auto send(void* buffer, const size_t size) -> void override
    {
#if defined(WIN32)
        if(::send(get_conn(), reinterpret_cast<char*>(buffer), static_cast<int>(size), 0) < 0) {
            const int32_t errNo = errno;
            std::string what("Socket error:");
            what += error_message(errNo);
            throw CommunicationException(what);
        }
#elif defined(LINUX)
        if(::send(get_conn(), buffer, size, 0) < 0) {
            const int32_t errNo = errno;
            std::string what("Socket error:");
            what += error_message(errNo);
            throw CommunicationException(what);
        }
#endif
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
        sockaddr_in addrIn;
        addrIn.sin_family = AF_INET;
        addrIn.sin_addr.s_addr = INADDR_ANY;
        addrIn.sin_port = htons(static_cast<uint16_t>(get_port()));

#if defined(LINUX)
        int32_t opt = 1;
        if(::setsockopt(get_socket(), SOL_SOCKET, SO_REUSEADDR | SO_REUSEPORT, &opt, sizeof(opt)) < 0) {
            const int32_t errNo = errno;
            std::string what("Socket setsockopt error: ");
            what += error_message(errNo);
            close();
            throw CommunicationException(what);
        }
#endif

        if(::bind(get_socket(), reinterpret_cast<sockaddr*>(&addrIn), sizeof(addrIn)) < 0) {
            const int32_t errNo = errno;
            std::string what("Server bind error: ");
            what += error_message(errNo);
            close();
            throw CommunicationException(what);
        }

#if defined(WIN32)
        if(::listen(get_socket(), SOMAXCONN) < 0)
#elif defined(LINUX)
        if(::listen(get_socket(), SOMAXCONN) < 0)
#endif
        {
            const int32_t errNo = errno;
            std::string what("Server listen error: ");
            what += error_message(errNo);
            close();
            throw CommunicationException(what);
        }

#if defined(WIN32)
        int32_t addrLen = sizeof(addrIn);
#elif defined(LINUX)
        socklen_t addrLen = sizeof(addrIn);
#endif
        set_conn(static_cast<int32_t>(accept(get_socket(), reinterpret_cast<sockaddr*>(&addrIn), &addrLen)));
        if(get_conn() < 0) {
            const int32_t errNo = errno;
            std::string what("Server accept error: ");
            what += error_message(errNo);
            close();
            throw CommunicationException(what);
        }
    }
};

class Client final : public DetailSocket
{
public:
    ~Client() = default;

public:
    auto open() -> void override
    {
#if defined(WIN32)
        sockaddr_in addrIn;
        addrIn.sin_family = AF_INET;
        if(inet_pton(AF_INET, get_address().c_str(), &addrIn.sin_addr) <= 0) {
            addrIn.sin_addr.s_addr = INADDR_NONE;
        }
        addrIn.sin_port = htons(static_cast<uint16_t>(get_port()));
#elif defined(LINUX)
        sockaddr_in addrIn;
        addrIn.sin_family = AF_INET;
        addrIn.sin_port = htons(static_cast<uint16_t>(get_port()));

        if(inet_pton(AF_INET, get_address().c_str(), &addrIn.sin_addr) <= 0) {
            const int32_t errNo = errno;
            std::string what("Client inet_pton error:");
            what += error_message(errNo);
            throw CommunicationException(what);
        }
#endif

        if(connect(get_socket(), reinterpret_cast<sockaddr*>(&addrIn), sizeof(addrIn)) < 0) {
            const int32_t errNo = errno;
            std::string what("Client connect error:");
            what += error_message(errNo);
            close();
            throw CommunicationException(what);
        }
        else {
            set_conn(get_socket());
        }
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
