#include <gtest/gtest.h>

#include "common/Exception.hpp"
#include "common/container/SizedQueue.hpp"

#include <memory>

namespace common::test
{
TEST(test_SizedQueue, push_back_drops_oldest_when_full)
{
    SizedQueue<int, 3> queue;
    for(int i = 0; i < 5; ++i) {
        queue.push_back(i);
    }
    ASSERT_EQ(queue.size(), 3u);
    ASSERT_EQ(queue.front(), 2);
    ASSERT_EQ(queue.back(), 4);
    queue.pop_front();
    ASSERT_EQ(queue.front(), 3);
}

TEST(test_SizedQueue, move_only_type)
{
    SizedQueue<std::unique_ptr<int>, 2> queue;
    queue.push_back(std::make_unique<int>(42));
    queue.emplace_back(std::make_unique<int>(7));
    ASSERT_EQ(queue.size(), 2u);
    ASSERT_EQ(*queue.front(), 42);
    ASSERT_EQ(*queue.back(), 7);
    queue.push_back(std::make_unique<int>(9));
    ASSERT_EQ(*queue.front(), 7);
    ASSERT_EQ(*queue.back(), 9);
}

TEST(test_SizedQueue, variadic_push_back_forwards_move_only_argument)
{
    // shared_ptr is constructible from unique_ptr&&, so this selects the
    // variadic push_back overload and exercises argument forwarding.
    SizedQueue<std::shared_ptr<int>, 2> queue;
    queue.push_back(std::make_unique<int>(42));
    ASSERT_EQ(queue.size(), 1u);
    ASSERT_EQ(*queue.front(), 42);
}

TEST(test_SizedQueue, empty_access_throws)
{
    SizedQueue<int, 3> queue;
    ASSERT_TRUE(queue.empty());
    EXPECT_THROW(queue.front(), OutOfRangeException);
    EXPECT_THROW(queue.back(), OutOfRangeException);
    EXPECT_THROW(queue.pop_front(), OutOfRangeException);
    ASSERT_TRUE(queue.empty());
    ASSERT_EQ(queue.size(), 0u);
}
} // namespace common::test
