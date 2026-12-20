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

#include <exception>
#include <string>

namespace common
{
class COMMON_LIB_API BaseException : public std::exception
{
protected :
    std::string _message;

    explicit BaseException(const char* prefix)
        : _message(prefix) { }
    BaseException(const char* prefix, const std::string& detail)
        : _message(detail.empty() ? std::string(prefix)
                                  : std::string(prefix) + ":" + detail) { }

public :
    const char* what() const noexcept override
    {
        return _message.c_str();
    }
};

class COMMON_LIB_API AlreadyRunningException : public BaseException
{
public :
    AlreadyRunningException()
        : BaseException("already running") { }
    AlreadyRunningException(const std::string& detail)
        : BaseException("already running", detail) { }
};

class COMMON_LIB_API BadHandlingException : public BaseException
{
public :
    BadHandlingException()
        : BaseException("bad handling") { }
    BadHandlingException(const std::string& detail)
        : BaseException("bad handling", detail) { }
};

class COMMON_LIB_API RuntimeException : public BaseException
{
public :
    RuntimeException()
        : BaseException("runtime error") { }
    RuntimeException(const std::string& detail)
        : BaseException("runtime error", detail) { }
};

class COMMON_LIB_API OutOfRangeException : public BaseException
{
public :
    OutOfRangeException()
        : BaseException("out of range") { }
    OutOfRangeException(const std::string& detail)
        : BaseException("out of range", detail) { }
};

class COMMON_LIB_API CommunicationException : public BaseException
{
public :
    CommunicationException()
        : BaseException("communication error") { }
    CommunicationException(const std::string& detail)
        : BaseException("communication error", detail) { }
};
} // namespace common
