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

#include "common/Exception.hpp"

#include <string>
#include <vector>

namespace common::test
{
namespace
{
// Churn same-size heap allocations so a dangling what() pointer would
// be overwritten instead of accidentally still reading the old message.
auto churnHeap() -> void
{
    std::vector<std::string> blocks;
    for(int i = 0; i < 64; ++i)
    {
        blocks.emplace_back(48, static_cast<char>('a' + (i % 26)));
    }
}

template <typename ExceptionType>
auto checkWhat(const std::string& expected) -> void
{
    try
    {
        throw ExceptionType();
    }
    catch(const std::exception& e)
    {
        churnHeap();
        EXPECT_STREQ(e.what(), expected.c_str());
    }
}

template <typename ExceptionType>
auto checkWhatWithDetail(const std::string& expected) -> void
{
    // Detail long enough that prefix:detail exceeds SSO capacity and
    // the message lives on the heap.
    const std::string detail = "detail-long-enough-to-force-heap-allocation";
    try
    {
        throw ExceptionType(detail);
    }
    catch(const std::exception& e)
    {
        churnHeap();
        EXPECT_STREQ(e.what(), (expected + ":" + detail).c_str());
        // what() must stay valid and identical across calls.
        EXPECT_STREQ(e.what(), (expected + ":" + detail).c_str());
    }
}
} // namespace

TEST(test_Exception, whatWithoutDetail)
{
    checkWhat<AlreadyRunningException>("already running");
    checkWhat<BadHandlingException>("bad handling");
    checkWhat<RuntimeException>("runtime error");
    checkWhat<OutOfRangeException>("out of range");
    checkWhat<CommunicationException>("communication error");
}

TEST(test_Exception, whatWithDetail)
{
    checkWhatWithDetail<AlreadyRunningException>("already running");
    checkWhatWithDetail<BadHandlingException>("bad handling");
    checkWhatWithDetail<RuntimeException>("runtime error");
    checkWhatWithDetail<OutOfRangeException>("out of range");
    checkWhatWithDetail<CommunicationException>("communication error");
}

TEST(test_Exception, whatSurvivesCopy)
{
    const BadHandlingException original("invalid thread handle value");
    const BadHandlingException copied = original;
    churnHeap();
    EXPECT_STREQ(copied.what(), "bad handling:invalid thread handle value");
}
} // namespace common::test
