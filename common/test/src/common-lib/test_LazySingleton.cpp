#include <gtest/gtest.h>

#include "common/Singleton.hpp"

#include <atomic>
#include <thread>
#include <vector>

namespace common::test
{
namespace
{
class CountedSingleton : public LazySingleton<CountedSingleton>
{
    friend class LazySingleton<CountedSingleton>;

public:
    static std::atomic<int> ctorCount;
    CountedSingleton()
    {
        ctorCount.fetch_add(1);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
};
std::atomic<int> CountedSingleton::ctorCount{0};
} // namespace

TEST(test_LazySingleton, concurrent_first_call_single_instance)
{
    constexpr int threadCount = 16;
    std::vector<std::shared_ptr<CountedSingleton>> results(threadCount);
    std::vector<std::thread> threads;
    for(int i = 0; i < threadCount; ++i) {
        threads.emplace_back([&results, i] { results[i] = CountedSingleton::get_instance(); });
    }
    for(auto& t : threads) {
        t.join();
    }
    ASSERT_EQ(CountedSingleton::ctorCount.load(), 1);
    for(int i = 1; i < threadCount; ++i) {
        ASSERT_EQ(results[i], results[0]);
    }
}
} // namespace common::test
