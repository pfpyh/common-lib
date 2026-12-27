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

#include "common/communication/serial/Uart.hpp"
#include "common/Logger.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>

#if defined(WINDOWS)
    #include <thread>
#elif defined(LINUX)
    #include <poll.h>

    #include <cerrno>
    #include <climits>
#endif

namespace common::communication
{
namespace detail
{
static auto ends_with(const std::string& line, const std::string& end) noexcept -> bool
{
    return line.size() >= end.size() && line.compare(line.size() - end.size(), end.size(), end) == 0;
}

class SerialHandler
{
public:
    virtual ~SerialHandler() = default;

#if defined(WINDOWS)
public:
    virtual auto Wrapper_CreateFile(LPCSTR lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode,
        LPSECURITY_ATTRIBUTES lpSecurityAttributes, DWORD dwCreationDisposition, DWORD dwFlagsAndAttributes,
        HANDLE hTemplateFile) -> HANDLE
    {
        return CreateFile(lpFileName, dwDesiredAccess, dwShareMode, lpSecurityAttributes, dwCreationDisposition,
            dwFlagsAndAttributes, hTemplateFile);
    }

    virtual auto Wrapper_CloseHandle(HANDLE hObject) -> void
    {
        CloseHandle(hObject);
    }

    virtual auto Wrapper_ReadFile(HANDLE hFile, LPVOID lpBuffer, DWORD nNumberOfBytesToRead,
        LPDWORD lpNumberOfBytesRead, LPOVERLAPPED lpOverlapped) -> bool
    {
        return ReadFile(hFile, lpBuffer, nNumberOfBytesToRead, lpNumberOfBytesRead, lpOverlapped);
    }

    virtual auto Wrapper_WriteFile(HANDLE hFile, LPCVOID lpBuffer, DWORD nNumberOfBytesToWrite,
        LPDWORD lpNumberOfBytesWritten, LPOVERLAPPED lpOverlapped) -> bool
    {
        return WriteFile(hFile, lpBuffer, nNumberOfBytesToWrite, lpNumberOfBytesWritten, lpOverlapped);
    }

    virtual auto Wrapper_GetCommState(HANDLE hFile, LPDCB lpDCB) -> bool
    {
        return GetCommState(hFile, lpDCB);
    }

    virtual auto Wrapper_SetCommState(HANDLE hFile, LPDCB lpDCB) -> bool
    {
        return SetCommState(hFile, lpDCB);
    }

    virtual auto Wrapper_SetCommTimeouts(HANDLE hFile, LPCOMMTIMEOUTS lpCommTimeouts) -> bool
    {
        return SetCommTimeouts(hFile, lpCommTimeouts);
    }
#elif defined(LINUX)
    virtual auto Wrapper_Open(const std::string& port, int32_t mode) -> int32_t
    {
        return ::open(port.c_str(), mode);
    }

    virtual auto Wrapper_Close(int32_t fd) -> void
    {
        ::close(fd);
    }

    virtual auto Wrapper_Poll(int32_t fd, int32_t timeoutMs) -> int32_t
    {
        pollfd target{fd, POLLIN, 0};
        return ::poll(&target, 1, timeoutMs);
    }

    virtual auto Wrapper_Read(int32_t fd, char* buffer, size_t size) -> ssize_t
    {
        return ::read(fd, buffer, size);
    }

    virtual auto Wrapper_Write(int32_t fd, const char* buffer, size_t size) -> bool
    {
        return ::write(fd, buffer, size) > 0 ? true : false;
    }
#endif
};

class UartImpl final : public Uart
{
private:
    const std::string _port;
    const Baudrate _baudrate;
    const uint8_t _mode;

    std::unique_ptr<SerialHandler> _handler;
    bool _isOpen = false;
    std::chrono::milliseconds _timeout{0}; // 0 : no limit

    using Clock = std::chrono::steady_clock;

#if defined(WINDOWS)
    static constexpr DWORD READ_SLICE_MS = 10;
    HANDLE _handle;
#elif defined(LINUX)
    int32_t _fd;
    std::string _pending; // received after the terminator of the last readline()
#endif

public:
    explicit UartImpl(const std::string& port, const Baudrate baudrate, const uint8_t mode,
        std::unique_ptr<SerialHandler> handler) noexcept
            : _port(port), _baudrate(baudrate), _mode(mode), _handler(std::move(handler))
    {}

    ~UartImpl()
    {
        if constexpr(STRICT_MODE_ENABLED) {
            if(_isOpen) {
                _ERROR_("Serial is not closed");
                std::fprintf(stderr, "Serial is not closed\n");
                std::abort();
            }
        }
    }

private:
    auto elapsed(const Clock::time_point start) const noexcept -> std::chrono::milliseconds
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start);
    }

    auto expired(const Clock::time_point start) const noexcept -> bool
    {
        return _timeout.count() > 0 && elapsed(start) >= _timeout;
    }

#if defined(WINDOWS)
    // Waits in short slices so that write() on another thread gets in: the handle is not overlapped.
    // bytesRead 0 : timed out. false : read error.
    auto receive(char* buffer, DWORD size, DWORD& bytesRead, const Clock::time_point start) noexcept -> bool
    {
        while(true) {
            bytesRead = 0;
            if(!_handler->Wrapper_ReadFile(_handle, buffer, size, &bytesRead, nullptr)) {
                return false;
            }
            if(bytesRead > 0 || expired(start)) {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
#elif defined(LINUX)
    // A write-only port never becomes readable, so waiting on it would not return.
    auto readable() const noexcept -> bool
    {
        return _isOpen && ((_mode & SERIAL_READ) == SERIAL_READ || (_mode & SERIAL_WRITE) != SERIAL_WRITE);
    }

    // Returns the number of bytes read, 0 or less on timeout, read error or disconnection.
    auto receive(char* buffer, size_t size, const Clock::time_point start) noexcept -> ssize_t
    {
        while(true) {
            int32_t wait = -1; // no limit
            if(_timeout.count() > 0) {
                const auto left = (_timeout - elapsed(start)).count();
                wait = static_cast<int32_t>(left <= 0 ? 0 : (left < INT_MAX ? left : INT_MAX));
            }

            const int32_t ready = _handler->Wrapper_Poll(_fd, wait);
            if(ready == 0) {
                return 0;
            }
            if(ready > 0) {
                const ssize_t readSize = _handler->Wrapper_Read(_fd, buffer, size);
                if(readSize >= 0 || (errno != EAGAIN && errno != EINTR)) {
                    return readSize;
                }
            }
            else if(errno != EINTR) {
                return -1;
            }
        }
    }
#endif

public:
    auto set_timeout(std::chrono::milliseconds timeout) noexcept -> void override
    {
        _timeout = timeout.count() > 0 ? timeout : std::chrono::milliseconds::zero();
    }

    auto open() -> bool override
    {
        if(_isOpen) {
            if constexpr(STRICT_MODE_ENABLED) {
                _ERROR_("Serial double open is not allow");
                std::fprintf(stderr, "Serial double open is not allow\n");
                std::abort();
            }
            else {
                _ERROR_("Already opened : %s", _port.c_str());
                return false;
            }
        }

#if defined(WINDOWS)
        int32_t generic = 0;
        if((_mode & SERIAL_READ) == SERIAL_READ) {
            generic |= GENERIC_READ;
        }
        if((_mode & SERIAL_WRITE) == SERIAL_WRITE) {
            generic |= GENERIC_WRITE;
        }

        _handle = _handler->Wrapper_CreateFile(_port.c_str(), generic, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if(_handle == INVALID_HANDLE_VALUE) {
            _ERROR_("Failed to serial open : %s", _port.c_str());
            return _isOpen;
        }

        DCB dcbSerialParams = {0};
        dcbSerialParams.DCBlength = sizeof(dcbSerialParams);
        if(!_handler->Wrapper_GetCommState(_handle, &dcbSerialParams)) {
            _ERROR_("Failed to get current serial parameters : %s", _port.c_str());
            _handler->Wrapper_CloseHandle(_handle);
            return _isOpen;
        }

        int32_t CBRBaudrate = _baudrate.to_speed();

        dcbSerialParams.BaudRate = CBRBaudrate;
        dcbSerialParams.ByteSize = 8;
        dcbSerialParams.StopBits = ONESTOPBIT;
        dcbSerialParams.Parity = NOPARITY;

        if(!_handler->Wrapper_SetCommState(_handle, &dcbSerialParams)) {
            _ERROR_("Failed to set serial parameters : %s", _port.c_str());
            _handler->Wrapper_CloseHandle(_handle);
            return _isOpen;
        }

        COMMTIMEOUTS timeouts = {0};
        // ReadFile returns as soon as something has arrived, or after READ_SLICE_MS
        timeouts.ReadIntervalTimeout = MAXDWORD;
        timeouts.ReadTotalTimeoutMultiplier = MAXDWORD;
        timeouts.ReadTotalTimeoutConstant = READ_SLICE_MS;
        timeouts.WriteTotalTimeoutConstant = 50;
        timeouts.WriteTotalTimeoutMultiplier = 10;

        if(!_handler->Wrapper_SetCommTimeouts(_handle, &timeouts)) {
            _ERROR_("Failed to set timeouts : %s", _port.c_str());
            _handler->Wrapper_CloseHandle(_handle);
            return _isOpen;
        }

        _isOpen = true;
        return _isOpen;
#elif defined(LINUX)
        uint16_t modeValue = 0;
        if((_mode & SERIAL_READ) == SERIAL_READ && (_mode & SERIAL_WRITE) != SERIAL_WRITE) {
            modeValue |= O_RDONLY;
        }
        else if((_mode & SERIAL_READ) != SERIAL_READ && (_mode & SERIAL_WRITE) == SERIAL_WRITE) {
            modeValue |= O_WRONLY;
        }
        else {
            modeValue |= O_RDWR;
        }

        _fd = _handler->Wrapper_Open(_port.c_str(), modeValue | O_NOCTTY | O_NDELAY);
        if(_fd == -1) {
            return _isOpen;
        }

        struct termios options;
        tcgetattr(_fd, &options);
        cfsetispeed(&options, _baudrate.to_speed());
        cfsetospeed(&options, _baudrate.to_speed());
        options.c_cflag |= (CLOCAL | CREAD);
        options.c_cflag &= ~PARENB;
        options.c_cflag &= ~CSTOPB;
        options.c_cflag &= ~CSIZE;
        options.c_cflag |= CS8;
        cfmakeraw(&options); // exchange bytes as they are: no line editing, echo or CR/LF translation

        tcsetattr(_fd, TCSANOW, &options);

        _isOpen = true;
        return _isOpen;
#endif
    }

    auto close() -> void override
    {
        if(_isOpen) {
#if defined(WINDOWS)
            _handler->Wrapper_CloseHandle(_handle);
#elif defined(LINUX)
            _handler->Wrapper_Close(_fd);
            _pending.clear();
#endif
            _isOpen = false;
        }
    }

    auto read(char* buffer, size_t size) noexcept -> bool override
    {
        if constexpr(STRICT_MODE_ENABLED) {
            if(!_isOpen) {
                _ERROR_("Serial is not opened");
                std::fprintf(stderr, "Serial is not opened\n");
                std::abort();
            }
        }

#if defined(WINDOWS)
        if(!_isOpen || size == 0) {
            return false;
        }

        DWORD bytesRead = 0;
        return receive(buffer, static_cast<DWORD>(size), bytesRead, Clock::now()) && bytesRead > 0;
#elif defined(LINUX)
        if(!_pending.empty()) {
            const size_t copied = _pending.copy(buffer, size);
            _pending.erase(0, copied);
            return (copied > 0);
        }

        if(!readable() || size == 0) {
            return false;
        }
        return receive(buffer, size, Clock::now()) > 0;
#endif
    }

    auto readline(EscapeSequence::type escapeSequence) noexcept -> std::string override
    {
        static std::array<std::string, EscapeSequence::MAX> EndOfLine{
            std::string(1, '\0'),
            std::string(1, '\n'),
            std::string("\r\n"),
        };
        static_assert(EndOfLine.size() == EscapeSequence::MAX, "Size of EndOfLine should be fulfilled");

        if constexpr(STRICT_MODE_ENABLED) {
            if(!_isOpen) {
                _ERROR_("Serial is not opened");
                std::fprintf(stderr, "Serial is not opened\n");
                std::abort();
            }
        }

        const std::string& end = EndOfLine[static_cast<size_t>(escapeSequence)];
        std::string line;
#if defined(WINDOWS)
        if(!_isOpen) {
            return line;
        }

        const auto start = Clock::now();
        char ch;
        DWORD bytesRead = 0;
        while(receive(&ch, 1, bytesRead, start) && bytesRead > 0) {
            line += ch;
            if(ends_with(line, end) || expired(start)) {
                break;
            }
        }
#elif defined(LINUX)
        if(!readable()) {
            return line;
        }

        const auto start = Clock::now();
        char buffer[256];
        bool found = false;
        bool received = false;

        while(!found) {
            if(_pending.empty()) {
                if(received && expired(start)) {
                    break;
                }
                const ssize_t readSize = receive(buffer, sizeof(buffer) - 1, start);
                if(readSize <= 0) {
                    break;
                }
                _pending.assign(buffer, static_cast<size_t>(readSize));
                received = true;
            }

            size_t consumed = 0;
            while(consumed < _pending.size() && !found) {
                line += _pending[consumed++];
                found = ends_with(line, end);
            }
            _pending.erase(0, consumed);
        }
#endif
        return line;
    }

    auto write(const char* buffer, size_t size) noexcept -> bool override
    {
        if constexpr(STRICT_MODE_ENABLED) {
            if(!_isOpen) {
                _ERROR_("Serial is not opened");
                std::fprintf(stderr, "Serial is not opened\n");
                std::abort();
            }
        }

#if defined(WINDOWS)
        [[maybe_unused]] DWORD bytesWritten;
        return _handler->Wrapper_WriteFile(_handle, buffer, static_cast<DWORD>(size), &bytesWritten, NULL);
#elif defined(LINUX)
        return _handler->Wrapper_Write(_fd, buffer, size);
#endif
    }
};
} // namespace detail

auto Uart::__create(const std::string& port, const Baudrate baudrate, const uint8_t mode) noexcept
    -> std::shared_ptr<Uart>
{
    return std::make_shared<detail::UartImpl>(port, baudrate, mode, std::make_unique<detail::SerialHandler>());
}
} // namespace common::communication
