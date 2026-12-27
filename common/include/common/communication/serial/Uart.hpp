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

#include "common/communication/serial/BaseSerial.hpp"
#include "common/Factory.hpp"

#include <chrono>

#if defined(WINDOWS)
    #define WIN32_LEAN_AND_MEAN
    #include <windows.h>
#elif defined(LINUX)
    #include <fcntl.h>
    #include <unistd.h>
    #include <termios.h>
#endif

namespace common::communication
{
static constexpr uint8_t SERIAL_READ = 0x01;
static constexpr uint8_t SERIAL_WRITE = 0x02;

class Baudrate;
struct EscapeSequence
{
    enum type : uint8_t
    {
        NULL_END = 0,    /*  \0  */
        LINE_FEED,       /*  \n  */
        CARRIAGE_RETURN, /* \r\n */
        MAX,
    };
};

inline constexpr auto get_default_escape() noexcept
{
#if defined(WINDOWS)
    return EscapeSequence::CARRIAGE_RETURN;
#else
    return EscapeSequence::LINE_FEED;
#endif
}

/**
 * @brief Cross-platform serial communication interface
 * 
 * This class provides a unified interface for serial port communication across different platforms.
 * It abstracts the underlying platform-specific implementation (Windows HANDLE / Linux file descriptor)
 * 
 * On Linux, open() puts the terminal into raw mode (cfmakeraw), so bytes are exchanged unchanged
 * regardless of the previous tty settings of the device.
 *
 * read() and readline() wait without limit unless set_timeout() is used.
 *
 * @warning Ensure proper resource management by calling close() before destruction.
 *          The destructor will automatically close open connections.
 */
class COMMON_LIB_API Uart : public BaseSerial, public Factory<Uart>
{
    friend class Factory<Uart>;

public:
    /**
     * @brief Sets how long read() and readline() wait for data
     *
     * @param timeout Limit of one call. 0 (default) or negative: no limit.
     *
     * @note A wait cannot be canceled. Use a non-zero timeout if the reading thread must be stoppable.
     *       To only check for data without waiting, use 1ms.
     * @note Do not call while read() or readline() is running on another thread.
     */
    virtual auto set_timeout(std::chrono::milliseconds timeout) noexcept -> void = 0;

    /**
     * @brief Reads data from the serial port
     *
     * Waits for the first byte, then returns what has arrived without waiting for the buffer to fill.
     * Data left over by readline() is returned first.
     *
     * @param buffer Pointer to the buffer where read data will be stored
     * @param size Maximum number of bytes to read into the buffer
     * @return bool True if any bytes were read. False on timeout, read error or disconnection.
     *
     * @note Waits without limit by default, see set_timeout(). The wait cannot be canceled.
     *       On Windows the timeout is checked about every 10ms.
     */
    virtual auto read(char* buffer, size_t size) noexcept -> bool = 0;

    /**
     * @brief Reads a line from the serial port
     *
     * Waits until the escape sequence is received. Data received after it is kept for the next
     * readline() or read(), and discarded by close().
     *
     * @param escapeSequence The escape sequence type to terminate the line (NULL_END, LINE_FEED, or CARRIAGE_RETURN)
     *                       Default is platform-dependent: CARRIAGE_RETURN on Windows, LINE_FEED on Linux
     * @return std::string The line including the escape sequence. On timeout, read error or disconnection,
     *                     the part received so far (may be empty).
     *
     * @note The timeout of set_timeout() limits the whole call, not the gap between bytes.
     *       Waits without limit by default. The wait cannot be canceled.
     *       On Windows the timeout is checked about every 10ms.
     */
    virtual auto readline(EscapeSequence::type escapeSequence = get_default_escape()) noexcept -> std::string = 0;

    /**
     * @brief Closes the port and discards data kept by readline()
     *
     * @warning Does not cancel read() or readline() waiting on another thread.
     *          Do not call it while one is waiting.
     */
    auto close() -> void override = 0;

    /**
     * @brief Writes data to the serial port
     * 
     * Sends the specified buffer contents to the connected serial device.
     * 
     * Platform-specific behavior:
     * - Windows: Uses WriteFile() API with timeout settings (50ms base + 10ms per byte)
     * - Linux: Uses write() system call, returns true if any bytes written (> 0)
     * 
     * @param buffer Pointer to the data buffer to transmit
     * @param size Number of bytes to write from the buffer
     * @return bool True if write operation completed successfully, false otherwise
     * 
     * @note Linux implementation returns true for any successful writes (> 0 bytes).
     *       Windows implementation relies on WriteFile() return value.
     *       Ensure buffer remains valid during the entire write operation.
     *       Does not guarantee all bytes are written in a single call.
     *       Windows: may be delayed while another thread waits in read() or readline().
     */
    virtual auto write(const char* buffer, size_t size) noexcept -> bool = 0;

private:
    /**
     * @brief Factory method for creating Uart instances
     * 
     * Creates a platform-specific implementation of the Uart interface.
     * This method is used internally by the Factory base class to instantiate
     * a concrete UartImpl object with the specified configuration.
     * 
     * @param port The serial port device name (e.g., "COM1" on Windows, "/dev/ttyUSB0" on Linux)
     * @param baudrate The communication baud rate (9600, 19200, 38400, 57600, or 115200)
     * @param mode The access mode flags - combination of SERIAL_READ (0x01) and SERIAL_WRITE (0x02)
     *             Use SERIAL_READ for read-only, SERIAL_WRITE for write-only, or both for read-write
     * @return std::shared_ptr<Uart> Shared pointer to a new Uart instance
     * 
     * @note The returned instance must call open() before performing I/O operations.
     *       The serial handler is automatically created and managed internally.
     */
    static auto __create(const std::string& port, const Baudrate baudrate, const uint8_t mode) noexcept
        -> std::shared_ptr<Uart>;
};

class COMMON_LIB_API Baudrate
{
public:
    enum type : uint8_t
    {
        _9600,
        _19200,
        _38400,
        _57600,
        _115200,
    };

    type _value = _9600;

public:
    Baudrate() = default;
    Baudrate(const type value) : _value(value) {};
    Baudrate(const uint32_t value)
    {
        switch(value) {
            case 9600:
                _value = _9600;
                break;
            case 19200:
                _value = _19200;
                break;
            case 38400:
                _value = _38400;
                break;
            case 57600:
                _value = _57600;
                break;
            case 115200:
                _value = _115200;
                break;
            default:
                _value = _9600;
                break;
        }
    }

    auto operator=(const type value) -> Baudrate
    {
        return Baudrate(value);
    }

    auto operator=(const uint32_t value) -> Baudrate
    {
        return Baudrate(value);
    }

    auto uint32_t() const
    {
        switch(_value) {
            case _9600:
                return 9600;
            case _19200:
                return 19200;
            case _38400:
                return 38400;
            case _57600:
                return 57600;
            case _115200:
                return 115200;
            default:
                return 0;
        }
    }

#if defined(WINDOWS)
    auto to_speed() const -> int32_t
    {
        switch(_value) {
            case Baudrate::_9600:
                return CBR_9600;
            case Baudrate::_19200:
                return CBR_19200;
            case Baudrate::_38400:
                return CBR_38400;
            case Baudrate::_57600:
                return CBR_57600;
            case Baudrate::_115200:
                return CBR_115200;
            default:
                return CBR_9600;
        };
    }
#elif defined(LINUX)
    auto to_speed() const -> speed_t
    {
        switch(_value) {
            case Baudrate::_9600:
                return B9600;
            case Baudrate::_19200:
                return B19200;
            case Baudrate::_38400:
                return B38400;
            case Baudrate::_57600:
                return B57600;
            case Baudrate::_115200:
                return B115200;
            default:
                return B9600;
        }
    }
#endif
};
} // namespace common::communication
