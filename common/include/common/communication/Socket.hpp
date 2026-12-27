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

#pragma once

#include "common/CommonHeader.hpp"
#include "common/NonCopyable.hpp"
#include "common/Factory.hpp"

#include <stdint.h>
#include <string>
#include <memory>

namespace common::communication
{
struct Protocol
{
    enum type : uint8_t
    {
        TCP,
        UDP
    };
};

struct Connection
{
    Protocol::type _protocol;
    std::string _address;
    uint32_t _port;
};

class COMMON_LIB_API SocketType
{
public:
    enum type : uint8_t
    {
        SERVER,
        CLIENT,
    };
};

/**
 * @brief Blocking IPv4 TCP socket.
 *
 * Failures are reported by throwing CommunicationException.
 */
class COMMON_LIB_API Socket : public NonCopyable, public Factory<Socket>
{
    friend class Factory<Socket>;

public:
    virtual ~Socket() = default;

public:
    static auto __create(SocketType::type socketType) -> std::shared_ptr<Socket>;

public:
    /**
     * @brief Creates the socket. A socket prepared earlier is closed first.
     *
     * @param address IPv4 address in dotted form. A server binds to it; an empty
     *                string or "0.0.0.0" binds to every interface. A client
     *                connects to it.
     * @param port    TCP port.
     * @throws CommunicationException if the socket cannot be created.
     */
    virtual auto prepare(const std::string& address, const int32_t port) -> void = 0;

    /**
     * @brief Server: binds, listens and blocks until one client is accepted.
     *        Client: connects to the server.
     *
     * The socket is closed on failure; call prepare() again before retrying.
     *
     * @throws CommunicationException on an invalid address or a socket error.
     */
    virtual auto open() -> void = 0;

    /**
     * @brief Closes the connection and the socket. Calling it again does nothing.
     */
    virtual auto close() -> void = 0;

    /**
     * @return The descriptor created by prepare(), or -1 if there is none.
     */
    virtual auto get_socket() noexcept -> int32_t = 0;

    /**
     * @brief Blocks until data arrives.
     *
     * @return Number of bytes received, at most size. 0 only if size is 0.
     * @throws CommunicationException if not connected, if the peer closed the
     *         connection, or on a socket error.
     */
    virtual auto read(void* buffer, const size_t size) -> size_t = 0;
    virtual auto read(char* buffer, const size_t size) -> size_t = 0;

    /**
     * @brief Waits up to millisecond for data.
     *
     * @return Number of bytes received, or 0 if the timeout expired.
     * @throws CommunicationException as for read() without a timeout.
     */
    virtual auto read(void* buffer, const size_t size, const uint32_t millisecond) -> size_t = 0;
    virtual auto read(char* buffer, const size_t size, const uint32_t millisecond) -> size_t = 0;

    /**
     * @brief Blocks until all size bytes are handed to the network stack.
     *
     * @throws CommunicationException if not connected or on a socket error,
     *         including a connection closed by the peer. Part of the data may
     *         already have been sent in that case.
     */
    virtual auto send(void* buffer, const size_t size) -> void = 0;
    virtual auto send(const char* buffer, const size_t size) -> void = 0;
};
} // namespace common::communication