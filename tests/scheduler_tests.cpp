#include "coreflow/scheduler.hpp"
#include "coreflow/task_graph.hpp"

#include <iostream>
#include <latch>
#include <stdexcept>
#include <string_view>

using namespace coreflow;

namespace {
void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void futures() {
    Scheduler pool(2);
    auto answer = pool.submit([p = std::make_unique<int>(42)] { return *p; });
    check(answer.get() == 42, "move-only capture lost");

    auto bad = pool.submit([] { throw std::logic_error("oops"); });
    try {
        bad.get();
        check(false, "exception lost");
    } catch (const std::logic_error& error) {
        check(std::string_view(error.what()) == "oops", "wrong error");
    }
    check(pool.submit([] { return 7; }).get() == 7, "worker stopped after exception");
}

void priority() {
    Scheduler pool(1);
    std::latch started(1), resume(1);
    std::vector<int> order;
    pool.submit([&] {
        started.count_down();
        resume.wait();
    });
    started.wait();
    pool.submit([&] { order.push_back(1); });
    pool.submit([&] { order.push_back(2); }, Priority::high);
    resume.count_down();
    pool.wait_idle();
    check(order == std::vector<int>{2, 1}, "normal job ran before high priority job");
}

void stealing() {
    Scheduler pool(2);
    std::latch started(1), resume(1);
    pool.submit([&] {
        started.count_down();
        resume.wait();
    });
    started.wait();
    // One job lands in each queue, but only one worker is free.
    auto a = pool.submit([] { return 3; });
    auto b = pool.submit([] { return 4; });
    int sum = a.get() + b.get();
    resume.count_down();
    pool.wait_idle();
    check(sum == 7 && pool.steals() > 0, "idle worker didn't steal");
}

void concurrent_producers(Policy policy) {
    constexpr int producers = 4, jobs = 1000;
    std::vector<std::atomic<int>> hits(producers * jobs);
    Scheduler pool(4, policy);
    {
        std::vector<std::jthread> threads;
        for (int p = 0; p < producers; ++p) {
            threads.emplace_back([&, p] {
                for (int i = p * jobs; i < (p + 1) * jobs; ++i)
                    pool.submit([&, i] { ++hits[i]; });
            });
        }
    }
    pool.wait_idle();
    for (auto& count : hits) check(count == 1, "job skipped or repeated");
    if (policy == Policy::shared_queue) check(pool.steals() == 0, "shared queue steal");
}

void drain() {
    std::atomic<int> count{0};
    {
        Scheduler pool(3);
        for (int i = 0; i < 100; ++i) {
            pool.submit([&] { pool.submit([&] { ++count; }); });
        }
    }
    check(count == 100, "destructor dropped nested tasks");
}

void graph() {
    Scheduler pool(3);
    TaskGraph graph;
    int x = 0, y = 0, sum = 0;
    auto a = graph.add([&] { x = 20; });
    auto b = graph.add([&] { y = 22; });
    graph.add([&] { sum += x + y; }, {a, b});
    graph.run(pool);
    graph.run(pool);
    check(sum == 84, "dependency or repeat run failed");

    TaskGraph failing;
    auto bad = failing.add([] { throw std::logic_error("bad parent"); });
    failing.add([&] { sum = -1; }, {bad});
    try {
        failing.run(pool);
        check(false, "graph swallowed an exception");
    } catch (const std::logic_error&) {
        check(sum == 84, "child ran after failure");
    }
}

void invalid_input() {
    try {
        Scheduler pool(0);
        check(false, "accepted zero workers");
    } catch (const std::invalid_argument&) {}
    try {
        TaskGraph graph;
        graph.add([] {}, {0});
        check(false, "accepted self dependency");
    } catch (const std::out_of_range&) {}
}
} // namespace

int main() try {
    invalid_input();
    futures();
    priority();
    stealing();
    concurrent_producers(Policy::shared_queue);
    concurrent_producers(Policy::work_stealing);
    drain();
    graph();
    std::cout << "All scheduler tests passed\n";
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
