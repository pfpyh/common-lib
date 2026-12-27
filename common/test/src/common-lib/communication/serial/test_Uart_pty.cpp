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

#include "common/communication/serial/Uart.hpp"

#if defined(LINUX)
    #include <poll.h>
    #include <stdlib.h>
    #include <sys/ioctl.h>

    #include <array>
    #include <atomic>
    #include <chrono>
    #include <string>
    #include <thread>

namespace common::communication::test
{
// Uart against a pseudo terminal: the slave side is the serial port, the master side is the device.
class test_Uart_pty : public ::testing::Test
{
protected:
    int _master = -1;
    int _slave = -1;
    std::shared_ptr<Uart> _uart;

    void SetUp() override
    {
        _master = posix_openpt(O_RDWR | O_NOCTTY);
        ASSERT_NE(_master, -1);
        ASSERT_EQ(grantpt(_master), 0);
        ASSERT_EQ(unlockpt(_master), 0);
        const char* port = ptsname(_master);
        ASSERT_NE(port, nullptr);
        _slave = ::open(port, O_RDWR | O_NOCTTY);
        ASSERT_NE(_slave, -1);
        _uart = Uart::create(port, Baudrate::_9600, SERIAL_READ | SERIAL_WRITE);
    }

    void TearDown() override
    {
        if(_uart) {
            _uart->close();
        }
        ::close(_slave);
        ::close(_master);
    }

    void set_raw()
    {
        termios options{};
        ASSERT_EQ(tcgetattr(_slave, &options), 0);
        cfmakeraw(&options);
        ASSERT_EQ(tcsetattr(_slave, TCSANOW, &options), 0);
    }

    // Writes from the device side and waits until the bytes are readable on the port.
    void device_send(const std::string& data)
    {
        ASSERT_EQ(::write(_master, data.data(), data.size()), static_cast<ssize_t>(data.size()));

        int available = 0;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while(std::chrono::steady_clock::now() < deadline) {
            ASSERT_EQ(ioctl(_slave, FIONREAD, &available), 0);
            if(available >= static_cast<int>(data.size())) {
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        FAIL() << "only " << available << " bytes arrived";
    }
};

TEST_F(test_Uart_pty, readline_keeps_partially_matched_terminator_once)
{
    set_raw();
    ASSERT_TRUE(_uart->open());

    device_send("a\rb\r\n");

    EXPECT_EQ(_uart->readline(EscapeSequence::CARRIAGE_RETURN), "a\rb\r\n");
}

TEST_F(test_Uart_pty, readline_keeps_repeated_terminator_head)
{
    set_raw();
    ASSERT_TRUE(_uart->open());

    device_send("a\r\r\n");

    EXPECT_EQ(_uart->readline(EscapeSequence::CARRIAGE_RETURN), "a\r\r\n");
}

TEST_F(test_Uart_pty, readline_keeps_data_after_terminator)
{
    set_raw();
    ASSERT_TRUE(_uart->open());

    device_send("one\r\ntwo\r\n");

    EXPECT_EQ(_uart->readline(EscapeSequence::CARRIAGE_RETURN), "one\r\n");
    EXPECT_EQ(_uart->readline(EscapeSequence::CARRIAGE_RETURN), "two\r\n");
}

TEST_F(test_Uart_pty, read_consumes_data_kept_by_readline)
{
    set_raw();
    ASSERT_TRUE(_uart->open());

    device_send("one\ntwo");
    EXPECT_EQ(_uart->readline(EscapeSequence::LINE_FEED), "one\n");

    std::array<char, 8> buffer{};
    EXPECT_TRUE(_uart->read(buffer.data(), 2));
    EXPECT_STREQ(buffer.data(), "tw");
    buffer.fill('\0');
    EXPECT_TRUE(_uart->read(buffer.data(), buffer.size()));
    EXPECT_STREQ(buffer.data(), "o");
    _uart->set_timeout(std::chrono::milliseconds(50));
    EXPECT_FALSE(_uart->read(buffer.data(), buffer.size()));
}

TEST_F(test_Uart_pty, close_discards_data_kept_by_readline)
{
    set_raw();
    ASSERT_TRUE(_uart->open());

    device_send("one\ntwo\n");
    EXPECT_EQ(_uart->readline(EscapeSequence::LINE_FEED), "one\n");
    _uart->close();

    ASSERT_TRUE(_uart->open());
    _uart->set_timeout(std::chrono::milliseconds(50));
    EXPECT_EQ(_uart->readline(EscapeSequence::LINE_FEED), "");
}

TEST_F(test_Uart_pty, readline_waits_for_delayed_terminator_by_default)
{
    set_raw();
    ASSERT_TRUE(_uart->open());

    std::thread device([this] {
        EXPECT_EQ(::write(_master, "ab", 2), 2);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        EXPECT_EQ(::write(_master, "c\n", 2), 2);
    });

    EXPECT_EQ(_uart->readline(EscapeSequence::LINE_FEED), "abc\n");
    device.join();
}

TEST_F(test_Uart_pty, readline_returns_partial_line_on_timeout)
{
    set_raw();
    ASSERT_TRUE(_uart->open());
    _uart->set_timeout(std::chrono::milliseconds(100));
    device_send("ab");

    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(_uart->readline(EscapeSequence::LINE_FEED), "ab");
    EXPECT_GE(std::chrono::steady_clock::now() - start, std::chrono::milliseconds(100));
}

TEST_F(test_Uart_pty, readline_timeout_limits_whole_call)
{
    set_raw();
    ASSERT_TRUE(_uart->open());
    _uart->set_timeout(std::chrono::milliseconds(200));

    // every gap is shorter than the timeout, all of them together are far longer
    std::atomic<bool> stop{false};
    std::thread device([this, &stop] {
        for(int i = 0; i < 100 && !stop; ++i) {
            EXPECT_EQ(::write(_master, "a", 1), 1);
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    });

    const auto start = std::chrono::steady_clock::now();
    const auto line = _uart->readline(EscapeSequence::LINE_FEED);
    const auto spent = std::chrono::steady_clock::now() - start;
    stop = true;
    device.join();

    EXPECT_FALSE(line.empty());
    EXPECT_LT(spent, std::chrono::milliseconds(1500));
}

TEST_F(test_Uart_pty, read_waits_for_first_byte_by_default)
{
    set_raw();
    ASSERT_TRUE(_uart->open());

    std::thread device([this] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        EXPECT_EQ(::write(_master, "x", 1), 1);
    });

    std::array<char, 8> buffer{};
    EXPECT_TRUE(_uart->read(buffer.data(), buffer.size()));
    EXPECT_STREQ(buffer.data(), "x");
    device.join();
}

TEST_F(test_Uart_pty, read_returns_false_on_timeout)
{
    set_raw();
    ASSERT_TRUE(_uart->open());
    _uart->set_timeout(std::chrono::milliseconds(100));

    std::array<char, 8> buffer{};
    const auto start = std::chrono::steady_clock::now();
    EXPECT_FALSE(_uart->read(buffer.data(), buffer.size()));
    EXPECT_GE(std::chrono::steady_clock::now() - start, std::chrono::milliseconds(100));
}

TEST_F(test_Uart_pty, disconnection_ends_wait_without_timeout)
{
    set_raw();
    ASSERT_TRUE(_uart->open());

    std::thread device([this] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        ::close(_master);
        _master = -1;
    });

    EXPECT_EQ(_uart->readline(EscapeSequence::LINE_FEED), "");
    device.join();
}

TEST_F(test_Uart_pty, write_only_port_does_not_wait)
{
    _uart = Uart::create(ptsname(_master), Baudrate::_9600, SERIAL_WRITE);
    ASSERT_TRUE(_uart->open());

    std::array<char, 8> buffer{};
    EXPECT_FALSE(_uart->read(buffer.data(), buffer.size()));
    EXPECT_EQ(_uart->readline(EscapeSequence::LINE_FEED), "");
}

// The port keeps the default tty settings here: open() itself has to make it raw.
TEST_F(test_Uart_pty, open_sets_raw_mode)
{
    ASSERT_TRUE(_uart->open());

    device_send("a\r\n");
    EXPECT_EQ(_uart->readline(EscapeSequence::CARRIAGE_RETURN), "a\r\n");

    pollfd echo{_master, POLLIN, 0};
    EXPECT_EQ(poll(&echo, 1, 100), 0) << "received data was echoed back to the device";

    ASSERT_TRUE(_uart->write("b\n", 2));
    ASSERT_EQ(poll(&echo, 1, 2000), 1);
    std::array<char, 8> buffer{};
    EXPECT_EQ(::read(_master, buffer.data(), buffer.size()), 2);
    EXPECT_STREQ(buffer.data(), "b\n");
}
} // namespace common::communication::test
#endif
