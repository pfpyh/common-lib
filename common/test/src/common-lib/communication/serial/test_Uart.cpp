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

#include <gtest/gtest.h>
#include <gmock/gmock.h>

#if defined(LINUX)
    #include <fcntl.h>
    #include <poll.h>
    #include <sys/ioctl.h>
    #include <termios.h>
    #include <unistd.h>

    #include <chrono>
    #include <string>
    #include <thread>
#endif

#include "../common/src/communication/serial/Uart.cpp"
#include "common/Logger.hpp"

#include <array>
#include <chrono>
#include <cstring>

namespace common::communication::detail::test
{
#if defined(WINDOWS)
class MockSerialHandler : public SerialHandler
{
public:
    MOCK_METHOD(
        HANDLE, Wrapper_CreateFile, (LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE), (override));
    MOCK_METHOD(void, Wrapper_CloseHandle, (HANDLE), (override));
    MOCK_METHOD(bool, Wrapper_ReadFile, (HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED), (override));
    MOCK_METHOD(bool, Wrapper_WriteFile, (HANDLE, LPCVOID, DWORD, LPDWORD, LPOVERLAPPED), (override));
    MOCK_METHOD(bool, Wrapper_GetCommState, (HANDLE, LPDCB), (override));
    MOCK_METHOD(bool, Wrapper_SetCommState, (HANDLE, LPDCB), (override));
    MOCK_METHOD(bool, Wrapper_SetCommTimeouts, (HANDLE, LPCOMMTIMEOUTS), (override));
};
#endif

#if defined(LINUX)
class MockSerialHandler : public SerialHandler
{
public:
    MOCK_METHOD(int32_t, Wrapper_Open, (const std::string&, int32_t), (override));
    MOCK_METHOD(void, Wrapper_Close, (int32_t), (override));
    MOCK_METHOD(int32_t, Wrapper_Poll, (int32_t, int32_t), (override));
    MOCK_METHOD(ssize_t, Wrapper_Read, (int32_t, char*, size_t), (override));
    MOCK_METHOD(bool, Wrapper_Write, (int32_t, const char*, size_t), (override));
};
#endif

static constexpr char TEST_SERIAL_PATH[] = "TestPath";

TEST(test_Uart, open_success)
{
    using namespace ::testing;

    // given
    auto mockHandler = std::make_unique<MockSerialHandler>();
    testing::Mock::AllowLeak(mockHandler.get());

    // when
#if defined(WINDOWS)
    EXPECT_CALL(*mockHandler, Wrapper_CreateFile(_, _, _, _, _, _, _))
        .WillOnce(Return(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(1))));
    EXPECT_CALL(*mockHandler, Wrapper_GetCommState(_, _)).WillOnce(Return(true));
    EXPECT_CALL(*mockHandler, Wrapper_SetCommState(_, _)).WillOnce(Return(true));
    EXPECT_CALL(*mockHandler, Wrapper_SetCommTimeouts(_, _)).WillOnce(Return(true));
    EXPECT_CALL(*mockHandler, Wrapper_CloseHandle(_)).Times(1);
#elif defined(LINUX)
    EXPECT_CALL(*mockHandler, Wrapper_Open(_, _)).WillOnce(Return(20));
#endif

    UartImpl serial(TEST_SERIAL_PATH, Baudrate::_9600, SERIAL_READ | SERIAL_WRITE, std::move(mockHandler));
    const auto isOpen = serial.open();
    serial.close();

    // then
    ASSERT_TRUE(isOpen);
}

TEST(test_Uart, open_success_without_close)
{
    using namespace ::testing;

    // given
    auto mockHandler = std::make_unique<MockSerialHandler>();

    // when
#if defined(WINDOWS)
    EXPECT_CALL(*mockHandler, Wrapper_CreateFile(_, _, _, _, _, _, _))
        .WillOnce(Return(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(1))));
    EXPECT_CALL(*mockHandler, Wrapper_GetCommState(_, _)).WillOnce(Return(true));
    EXPECT_CALL(*mockHandler, Wrapper_SetCommState(_, _)).WillOnce(Return(true));
    EXPECT_CALL(*mockHandler, Wrapper_SetCommTimeouts(_, _)).WillOnce(Return(true));
    EXPECT_CALL(*mockHandler, Wrapper_CloseHandle(_)).Times(1);
#elif defined(LINUX)
    EXPECT_CALL(*mockHandler, Wrapper_Open(_, _)).WillOnce(Return(20));
#endif

    auto* serial = new UartImpl(TEST_SERIAL_PATH, Baudrate::_9600, SERIAL_READ | SERIAL_WRITE, std::move(mockHandler));
    const auto isOpen = serial->open();

    // then
    ASSERT_TRUE(isOpen);
#if STRICT_MODE_ENABLED
    ASSERT_DEATH({ delete serial; }, "Serial is not closed");
#endif
    serial->close();
    delete serial;
}

TEST(test_Uart, open_double)
{
    using namespace ::testing;

    // given
    auto mockHandler = std::make_unique<MockSerialHandler>();

    // when & then
#if defined(WINDOWS)
    EXPECT_CALL(*mockHandler, Wrapper_CreateFile(_, _, _, _, _, _, _))
        .WillOnce(Return(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(1))));
    EXPECT_CALL(*mockHandler, Wrapper_GetCommState(_, _)).WillOnce(Return(true));
    EXPECT_CALL(*mockHandler, Wrapper_SetCommState(_, _)).WillOnce(Return(true));
    EXPECT_CALL(*mockHandler, Wrapper_SetCommTimeouts(_, _)).WillOnce(Return(true));
    EXPECT_CALL(*mockHandler, Wrapper_CloseHandle(_)).Times(1);
#elif defined(LINUX)
    EXPECT_CALL(*mockHandler, Wrapper_Open(_, _)).WillOnce(Return(20));
#endif

    auto* serial = new UartImpl(TEST_SERIAL_PATH, Baudrate::_9600, SERIAL_READ | SERIAL_WRITE, std::move(mockHandler));
    const auto isOpen = serial->open();
    ASSERT_TRUE(isOpen);
    _INFO_("STRICT_MODE_ENABLED=%d", STRICT_MODE_ENABLED);
#if STRICT_MODE_ENABLED
    ASSERT_DEATH({ serial->open(); }, "Serial double open is not allow");
#else
    ASSERT_FALSE(serial->open());
#endif
    serial->close();
    delete serial;
}

TEST(test_Uart, read_success)
{
    using namespace ::testing;

    // given
    auto mockHandler = std::make_unique<MockSerialHandler>();
    testing::Mock::AllowLeak(mockHandler.get());

    const std::array<char, 4> input{'T', 'E', 'S', 'T'};

    // when
#if defined(WINDOWS)
    EXPECT_CALL(*mockHandler, Wrapper_CreateFile(_, _, _, _, _, _, _))
        .WillOnce(Return(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(1))));
    EXPECT_CALL(*mockHandler, Wrapper_GetCommState(_, _)).WillOnce(Return(true));
    EXPECT_CALL(*mockHandler, Wrapper_SetCommState(_, _)).WillOnce(Return(true));
    EXPECT_CALL(*mockHandler, Wrapper_SetCommTimeouts(_, _)).WillOnce(Return(true));
    EXPECT_CALL(*mockHandler, Wrapper_CloseHandle(_)).Times(1);
    EXPECT_CALL(*mockHandler, Wrapper_ReadFile(::testing::_, ::testing::_, ::testing::_, ::testing::_, ::testing::_))
        .WillOnce([&input]([[maybe_unused]] HANDLE hFile, LPVOID lpBuffer, DWORD nNumberOfBytesToRead,
                      LPDWORD lpNumberOfBytesRead, [[maybe_unused]] LPOVERLAPPED lpOverlapped) -> bool {
            const DWORD count = nNumberOfBytesToRead < 4 ? nNumberOfBytesToRead : 4;
            std::memcpy(lpBuffer, input.data(), count);
            *lpNumberOfBytesRead = count;
            return true;
        });
#elif defined(LINUX)
    EXPECT_CALL(*mockHandler, Wrapper_Open(_, _)).WillOnce(Return(20));
    EXPECT_CALL(*mockHandler, Wrapper_Poll(_, _)).WillRepeatedly(Return(1));
    EXPECT_CALL(*mockHandler, Wrapper_Read(_, _, _))
        .WillRepeatedly([&input]([[maybe_unused]] int32_t fd, char* buffer, [[maybe_unused]] size_t size) -> ssize_t {
            ssize_t readSize = 0;
            for(size_t i = 0; i < size; ++i) {
                if(i > input.size())
                    break;

                buffer[i] = input[i];
                ++readSize;
            }
            return readSize;
        });
#endif

    UartImpl serial(TEST_SERIAL_PATH, Baudrate::_9600, SERIAL_READ, std::move(mockHandler));
    char buffer[4] = {
        0,
    };
    serial.open();
    auto success = serial.read(buffer, 4);
    serial.close();

    // then
    ASSERT_TRUE(success);
    for(uint8_t i = 0; i < 4; ++i) {
        ASSERT_EQ(buffer[i], input.at(i));
    }
}

#if STRICT_MODE_ENABLED
TEST(test_Uart, read_without_open)
{
    using namespace ::testing;

    // given
    auto mockHandler = std::make_unique<MockSerialHandler>();
    testing::Mock::AllowLeak(mockHandler.get());

    // when
    UartImpl serial(TEST_SERIAL_PATH, Baudrate::_9600, SERIAL_READ, std::move(mockHandler));
    char buffer[4] = {
        0,
    };

    // then
    ASSERT_DEATH({ serial.read(buffer, 4); }, "Serial is not opened");
}
#endif

TEST(test_Uart, readline_success)
{
    using namespace ::testing;

    // given
    auto mockHandler = std::make_unique<MockSerialHandler>();
    testing::Mock::AllowLeak(mockHandler.get());

    const std::array<char, 4> input{'T', 'E', 'S', 'T'};

    // when
#if defined(WINDOWS)
    EXPECT_CALL(*mockHandler, Wrapper_CreateFile(_, _, _, _, _, _, _))
        .WillOnce(Return(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(1))));
    EXPECT_CALL(*mockHandler, Wrapper_GetCommState(_, _)).WillOnce(Return(true));
    EXPECT_CALL(*mockHandler, Wrapper_SetCommState(_, _)).WillOnce(Return(true));
    EXPECT_CALL(*mockHandler, Wrapper_SetCommTimeouts(_, _)).WillOnce(Return(true));
    EXPECT_CALL(*mockHandler, Wrapper_CloseHandle(_)).Times(1);
    EXPECT_CALL(*mockHandler, Wrapper_ReadFile(::testing::_, ::testing::_, ::testing::_, ::testing::_, ::testing::_))
        .WillRepeatedly(
            [&input]([[maybe_unused]] HANDLE hFile, LPVOID lpBuffer, [[maybe_unused]] DWORD nNumberOfBytesToWrite,
                LPDWORD lpNumberOfBytesWritten, [[maybe_unused]] LPOVERLAPPED lpOverlapped) -> bool {
                static size_t index = 0;
                if(index == 4) {
                    *lpNumberOfBytesWritten = 0;
                    return true;
                } // timeout: success with no data
                *reinterpret_cast<char*>(lpBuffer) = input[index++];
                *lpNumberOfBytesWritten = 1;
                return true;
            });
#elif defined(LINUX)
    EXPECT_CALL(*mockHandler, Wrapper_Open(_, _)).WillOnce(Return(20));
    EXPECT_CALL(*mockHandler, Wrapper_Poll(_, _)).WillRepeatedly(Return(1));
    EXPECT_CALL(*mockHandler, Wrapper_Read(_, _, _))
        .WillRepeatedly([&input]([[maybe_unused]] int32_t fd, [[maybe_unused]] char* buffer,
                            [[maybe_unused]] size_t size) -> ssize_t {
            static size_t index = 0;
            if(index >= input.size()) {
                return 0;
            }
            buffer[0] = input[index++];
            return 1;
        });
#endif

    UartImpl serial(TEST_SERIAL_PATH, Baudrate::_9600, SERIAL_READ, std::move(mockHandler));
    serial.open();
    serial.set_timeout(std::chrono::milliseconds(50)); // no terminator in the input
    const std::string result(serial.readline(EscapeSequence::NULL_END));
    serial.close();

    // then
    ASSERT_EQ(result, "TEST");
}

#if STRICT_MODE_ENABLED
TEST(test_Uart, readline_without_open)
{
    using namespace ::testing;

    // given
    auto mockHandler = std::make_unique<MockSerialHandler>();
    testing::Mock::AllowLeak(mockHandler.get());

    // when
    UartImpl serial(TEST_SERIAL_PATH, Baudrate::_9600, SERIAL_WRITE, std::move(mockHandler));

    // then
    ASSERT_DEATH({ std::string result(serial.readline(EscapeSequence::NULL_END)); }, "Serial is not opened");
}
#endif

TEST(test_Uart, write_success)
{
    using namespace ::testing;

    // given
    auto mockHandler = std::make_unique<MockSerialHandler>();
    testing::Mock::AllowLeak(mockHandler.get());

// when
#if defined(WINDOWS)
    EXPECT_CALL(*mockHandler, Wrapper_CreateFile(_, _, _, _, _, _, _))
        .WillOnce(Return(reinterpret_cast<HANDLE>(static_cast<uintptr_t>(1))));
    EXPECT_CALL(*mockHandler, Wrapper_GetCommState(_, _)).WillOnce(Return(true));
    EXPECT_CALL(*mockHandler, Wrapper_SetCommState(_, _)).WillOnce(Return(true));
    EXPECT_CALL(*mockHandler, Wrapper_SetCommTimeouts(_, _)).WillOnce(Return(true));
    EXPECT_CALL(*mockHandler, Wrapper_CloseHandle(_)).Times(1);
    EXPECT_CALL(*mockHandler, Wrapper_WriteFile(_, _, _, _, _)).WillOnce(Return(true));
#elif defined(LINUX)
    EXPECT_CALL(*mockHandler, Wrapper_Open(_, _)).WillOnce(Return(20));
    EXPECT_CALL(*mockHandler, Wrapper_Write(_, _, _)).WillOnce(Return(true));
#endif

    UartImpl serial(TEST_SERIAL_PATH, Baudrate::_9600, SERIAL_WRITE, std::move(mockHandler));

    const auto buffer = "Test";
    serial.open();
    const bool rtn = serial.write(buffer, sizeof(buffer));
    serial.close();

    // then
    ASSERT_TRUE(rtn);
}

#if STRICT_MODE_ENABLED
TEST(test_Uart, write_without_open)
{
    using namespace ::testing;

    // given
    auto mockHandler = std::make_unique<MockSerialHandler>();
    testing::Mock::AllowLeak(mockHandler.get());

    // when
    UartImpl serial(TEST_SERIAL_PATH, Baudrate::_9600, SERIAL_WRITE, std::move(mockHandler));
    const auto buffer = "Test";

    // then
    ASSERT_DEATH({ serial.write(buffer, sizeof(buffer)); }, "Serial is not opened");
}
#endif

TEST(test_Uart, open_nonexistent_port)
{
    // given
    const auto serial = Uart::create("common-lib-no-such-port", Baudrate::_9600, SERIAL_READ | SERIAL_WRITE);

    // when
    const bool isOpen = serial->open();

    // then
    ASSERT_FALSE(isOpen);
}

#if defined(LINUX)
// Uart::create() connected to a pseudo terminal. The test is the device on the master side.
class test_UartTerminal : public ::testing::Test
{
protected:
    int32_t _master = -1;
    int32_t _slave = -1;
    std::shared_ptr<Uart> _serial;

    void SetUp() override
    {
        _master = ::posix_openpt(O_RDWR | O_NOCTTY);
        ASSERT_NE(_master, -1);
        ASSERT_EQ(::grantpt(_master), 0);
        ASSERT_EQ(::unlockpt(_master), 0);
        const char* path = ::ptsname(_master);
        ASSERT_NE(path, nullptr);

        // The default terminal settings would translate '\r' into '\n'.
        _slave = ::open(path, O_RDWR | O_NOCTTY);
        ASSERT_NE(_slave, -1);
        termios options{};
        ASSERT_EQ(::tcgetattr(_slave, &options), 0);
        ::cfmakeraw(&options);
        ASSERT_EQ(::tcsetattr(_slave, TCSANOW, &options), 0);

        _serial = Uart::create(path, Baudrate::_9600, SERIAL_READ | SERIAL_WRITE);
        ASSERT_TRUE(_serial->open());
    }

    void TearDown() override
    {
        if(_serial) {
            _serial->close();
        }
        if(_slave != -1) {
            ::close(_slave);
        }
        if(_master != -1) {
            ::close(_master);
        }
    }

    // Sends from the device and waits until the data can be read from the port.
    void send(const std::string& data)
    {
        ASSERT_EQ(::write(_master, data.data(), data.size()), static_cast<ssize_t>(data.size()));

        int32_t available = 0;
        for(int32_t retry = 0; retry < 1000; ++retry) {
            ASSERT_EQ(::ioctl(_slave, FIONREAD, &available), 0);
            if(available >= static_cast<int32_t>(data.size())) {
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        FAIL() << "data did not arrive: " << available << " of " << data.size() << " bytes";
    }

    // Receives at the device up to size bytes written to the port.
    auto receive(const size_t size) -> std::string
    {
        std::string data(size, '\0');
        size_t received = 0;
        pollfd target{_master, POLLIN, 0};
        while(received < size && ::poll(&target, 1, 1000) > 0) {
            const ssize_t count = ::read(_master, &data[received], size - received);
            if(count <= 0) {
                break;
            }
            received += static_cast<size_t>(count);
        }
        data.resize(received);
        return data;
    }
};

TEST_F(test_UartTerminal, write_to_device)
{
    ASSERT_TRUE(_serial->write("ping", 4));
    ASSERT_EQ(receive(4), "ping");
}

TEST_F(test_UartTerminal, read_from_device)
{
    // given
    ASSERT_NO_FATAL_FAILURE(send("pong"));

    // when
    std::array<char, 4> buffer{};
    const bool success = _serial->read(buffer.data(), buffer.size());

    // then
    ASSERT_TRUE(success);
    ASSERT_EQ(std::string(buffer.data(), buffer.size()), "pong");
}

TEST_F(test_UartTerminal, reopen_after_close)
{
    // when
    _serial->close();

    // then
    ASSERT_TRUE(_serial->open());
    ASSERT_TRUE(_serial->write("ping", 4));
    ASSERT_EQ(receive(4), "ping");
}

TEST_F(test_UartTerminal, readline_crlf)
{
    ASSERT_NO_FATAL_FAILURE(send("line\r\n"));
    ASSERT_EQ(_serial->readline(EscapeSequence::CARRIAGE_RETURN), "line\r\n");
}

TEST_F(test_UartTerminal, readline_crlf_after_carriage_return)
{
    ASSERT_NO_FATAL_FAILURE(send("line\r\r\n"));
    ASSERT_EQ(_serial->readline(EscapeSequence::CARRIAGE_RETURN), "line\r\r\n");
}

TEST_F(test_UartTerminal, readline_crlf_without_terminator)
{
    // given
    ASSERT_NO_FATAL_FAILURE(send("line"));

    // Hanging up the device ends the input, also for a readline that waits for more data.
    std::thread device([this] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        ::close(_master);
        _master = -1;
    });

    // when
    const auto line = _serial->readline(EscapeSequence::CARRIAGE_RETURN);
    device.join();

    // then
    ASSERT_EQ(line, "line");
}
#endif
} // namespace common::communication::detail::test
