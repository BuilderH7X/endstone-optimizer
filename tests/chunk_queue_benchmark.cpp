// Build against the pinned Endstone queue source. No Bedrock runtime is linked.
#include "endstone/core/level/prioritised_task_queue.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <new>
#include <numeric>
#include <stdexcept>
#include <tuple>
#include <vector>

namespace {
bool count_allocations = false;
std::size_t allocations = 0;

void require(bool condition)
{
    if (!condition) {
        throw std::runtime_error("Chunk queue behavior changed");
    }
}
}  // namespace

void *operator new(std::size_t size)
{
    if (count_allocations) {
        ++allocations;
    }
    if (auto *memory = std::malloc(size == 0 ? 1 : size)) {
        return memory;
    }
    throw std::bad_alloc{};
}

void operator delete(void *memory) noexcept
{
    std::free(memory);
}

void operator delete(void *memory, std::size_t) noexcept
{
    std::free(memory);
}

int main()
{
    using Queue = endstone::core::PrioritisedTaskQueue;
    constexpr int task_count = 4096;
    constexpr int passes = 32;
    constexpr auto state = ChunkState::Loaded;
    Queue queue;
    std::vector<std::shared_ptr<Queue::PrioritisedQueuedTask>> tasks;
    std::vector<int> priorities(task_count, 32);
    for (int i = 0; i < task_count; ++i) {
        tasks.push_back(queue.queueTask({ChunkPos(i, -i), state}, priorities[i]));
        require(!tasks.back()->queue());
    }

    // Time only the reprioritization path. Use the same operations again to count allocations.
    const auto reprioritize = [&](int pass) {
        for (int i = 0; i < task_count; ++i) {
            const int slot = (i * 2053) % task_count;
            const int priority = (slot + pass) % 31;
            require(tasks[slot]->raisePriority(priority));
            require(!tasks[slot]->raisePriority(priority));
            require(tasks[slot]->lowerPriority(priority + 32));
            require(!tasks[slot]->lowerPriority(priority + 32));
            priorities[slot] = priority + 32;
        }
    };
    const auto start = std::chrono::steady_clock::now();
    for (int pass = 0; pass < passes; ++pass) {
        reprioritize(pass);
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    count_allocations = true;
    reprioritize(passes);
    count_allocations = false;

    std::vector<int> expected(task_count);
    std::iota(expected.begin(), expected.end(), 0);
    for (int i = 0; i < task_count; i += 7) {
        require(tasks[i]->cancel());
        require(!tasks[i]->cancel());
        require(!tasks[i]->queue());
    }
    std::erase_if(expected, [](int i) { return i % 7 == 0; });
    std::sort(expected.begin(), expected.end(),
              [&](int a, int b) { return std::tie(priorities[a], a) < std::tie(priorities[b], b); });
    for (const int i : expected) {
        require(queue.peekFirst() == tasks[i]);
        const auto task = queue.pollTask();
        require(task && task->first == ChunkPos(i, -i) && task->second == state);
    }
    require(!queue.pollTask() && !queue.peekFirst());
    std::cout << std::chrono::duration<double, std::milli>(elapsed).count() << ' ' << allocations << ' '
              << expected.size() << '\n';
}
