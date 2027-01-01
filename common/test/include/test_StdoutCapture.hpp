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

#include <cstdio>
#include <string>

#if defined(WIN32)
    #include <io.h>
#else
    #include <unistd.h>
#endif

namespace common::test_util
{
/**
 * @brief Captures text written to stdout (file descriptor 1) (COMMO-96).
 *
 * Redirects file descriptor 1 to a temporary file so that output written
 * through std::cout is captured even when the library under test links its
 * own C++ runtime (for example zig libc++ built statically), where swapping
 * std::cout's streambuf in the test executable would not affect the
 * library's std::cout. The logger writes LogError to std::cout, so tests
 * use this to check that an error was reported.
 *
 * The original stdout is restored in stop() or in the destructor. Only one
 * capture may be active at a time (tests are single-threaded).
 */
class StdoutCapture
{
private:
    std::FILE* _file{nullptr};
    int _savedFd{-1};

public:
    StdoutCapture()
    {
        std::fflush(stdout);
#if defined(WIN32)
        // MSVC marks tmpfile() deprecated (C4996) in favour of tmpfile_s().
        if(tmpfile_s(&_file) != 0) {
            _file = nullptr;
            return;
        }
#else
        _file = std::tmpfile();
        if(_file == nullptr) {
            return;
        }
#endif
#if defined(WIN32)
        _savedFd = _dup(_fileno(stdout));
        if(_savedFd < 0) {
            std::fclose(_file);
            _file = nullptr;
            return;
        }
        _dup2(_fileno(_file), _fileno(stdout));
#else
        _savedFd = dup(STDOUT_FILENO);
        if(_savedFd < 0) {
            std::fclose(_file);
            _file = nullptr;
            return;
        }
        dup2(fileno(_file), STDOUT_FILENO);
#endif
    }

    ~StdoutCapture()
    {
        stop();
    }

    StdoutCapture(const StdoutCapture&) = delete;
    auto operator=(const StdoutCapture&) -> StdoutCapture& = delete;

    /**
     * @brief Restores stdout and returns everything written while capturing.
     */
    auto stop() -> std::string
    {
        if(_file == nullptr) {
            return {};
        }

        std::fflush(stdout);
#if defined(WIN32)
        _dup2(_savedFd, _fileno(stdout));
        _close(_savedFd);
#else
        dup2(_savedFd, STDOUT_FILENO);
        close(_savedFd);
#endif
        _savedFd = -1;

        std::string captured;
        if(std::fseek(_file, 0, SEEK_END) == 0) {
            const long size = std::ftell(_file);
            if(size > 0) {
                captured.resize(static_cast<size_t>(size));
                std::fseek(_file, 0, SEEK_SET);
                const auto read = std::fread(captured.data(), 1, captured.size(), _file);
                captured.resize(read);
            }
        }
        std::fclose(_file);
        _file = nullptr;
        return captured;
    }
};
} // namespace common::test_util
