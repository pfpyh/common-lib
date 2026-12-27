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

#include "common/utils/String.hpp"

#include <string>

namespace common::test
{
TEST(test_String, stringToHexEmptyString)
{
    EXPECT_EQ(utils::string_to_hex(""), "");
}

TEST(test_String, stringToHexSingleChar)
{
    EXPECT_EQ(utils::string_to_hex("A"), "0x41");
}

TEST(test_String, stringToHexSeparatesBytesWithSpace)
{
    EXPECT_EQ(utils::string_to_hex("AB"), "0x41 0x42");
}

TEST(test_String, stringToHexZeroPadsUppercase)
{
    EXPECT_EQ(utils::string_to_hex("\x0A"), "0x0A");
}

TEST(test_String, stringToHexHighBitChar)
{
    EXPECT_EQ(utils::string_to_hex("\xFF"), "0xFF");
}

TEST(test_String, stringToHexEmbeddedNull)
{
    EXPECT_EQ(utils::string_to_hex(std::string("a\0b", 3)), "0x61 0x00 0x62");
}
} // namespace common::test
