/**********************************************************************
MIT License

Copyright (c) 2026 Park Younghwan
**********************************************************************/

// The per-header translation units under src/standalone/ are the
// actual regression check: each public header is compiled as the
// first include, with project platform/strict-mode definitions
// undefined (see common/test/CMakeLists.txt). This test only
// anchors the check in the test list (36 headers).
#include <gtest/gtest.h>

namespace common::test
{
TEST(test_StandaloneHeaders, public_headers_compile)
{
    SUCCEED();
}
} // namespace common::test
