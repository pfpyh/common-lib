// Temporary: verifies that the Linux Release required check blocks merge. DO NOT MERGE.
#include <gtest/gtest.h>

TEST(test_RulesetCheck, linux_release_only_failure)
{
#if defined(__linux__) && defined(NDEBUG)
    FAIL() << "COMMO-102: intentional Linux Release-only failure";
#else
    SUCCEED();
#endif
}
