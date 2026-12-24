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

#pragma once

#include "common/communication/Socket.hpp"

#include <asio/io_context.hpp>
#include <asio/ip/address.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/ip/udp.hpp>

#include <cstdint>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>

namespace common::test_util
{
/**
 * @brief Finds a currently unused local port for tests (COMMO-71).
 *
 * Binds to port 0 so the OS picks a free port, reads the port back and
 * releases it again. Tests use this instead of hard-coded ports so that
 * concurrently running test processes (ctest -j) and leftover sockets on
 * the CI host cannot collide.
 *
 * @note The port is released before returning, so it is also usable as a
 *       "nothing listens here" port. A port is never handed out twice by
 *       the same process.
 */
inline auto findFreePort(communication::Protocol::type protocol, const std::string& address = "127.0.0.1") -> uint16_t
{
    static std::mutex mutex;
    static std::set<uint32_t> issued;
    std::lock_guard<std::mutex> lock(mutex);

    const auto addr = ::asio::ip::make_address(address);
    for(int attempt = 0; attempt < 100; ++attempt) {
        ::asio::io_context context;
        uint16_t port = 0;
        if(protocol == communication::Protocol::TCP) {
            ::asio::ip::tcp::acceptor acceptor(context, ::asio::ip::tcp::endpoint(addr, 0));
            port = acceptor.local_endpoint().port();
        } else {
            ::asio::ip::udp::socket socket(context, ::asio::ip::udp::endpoint(addr, 0));
            port = socket.local_endpoint().port();
        }

        const uint32_t key = (static_cast<uint32_t>(protocol) << 16) | port;
        if(issued.insert(key).second) {
            return port;
        }
    }
    throw std::runtime_error("findFreePort: no free port found");
}

inline auto findFreeTcpPort() -> uint16_t
{
    return findFreePort(communication::Protocol::TCP);
}

inline auto findFreeUdpPort() -> uint16_t
{
    return findFreePort(communication::Protocol::UDP);
}
} // namespace common::test_util
