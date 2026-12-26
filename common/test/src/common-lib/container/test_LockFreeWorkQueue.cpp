#include <gtest/gtest.h>

#include "common/container/LockFreeWorkQueue.hpp"

namespace common::test
{
TEST(test_LockFreeWorkQueue, pop_empty_never_pushed)
{
    LockFreeWorkQueue<int> queue(8);
    int value = -1;
    ASSERT_FALSE(queue.pop(value));
    ASSERT_EQ(value, -1);
    ASSERT_TRUE(queue.empty());
    ASSERT_EQ(queue.size(), 0u);
}

TEST(test_LockFreeWorkQueue, push_pop_lifo_after_resize)
{
    LockFreeWorkQueue<int> queue(8);
    for(int i = 0; i < 1000; ++i) {
        queue.push(i);
    }
    for(int i = 999; i >= 0; --i) {
        int value = -1;
        ASSERT_TRUE(queue.pop(value));
        ASSERT_EQ(value, i);
    }
    int value = -1;
    ASSERT_FALSE(queue.pop(value));
}
} // namespace common::test
