#pragma once

#include <atomic>
#include <cstddef>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace coreflow {

enum class Policy { work_stealing, shared_queue };
enum class Priority { normal, high };

class Scheduler {
public:
    explicit Scheduler(std::size_t workers, Policy policy = Policy::work_stealing,
                       bool pin_threads = false);
    ~Scheduler();

    Scheduler(const Scheduler&) = delete;
    Scheduler& operator=(const Scheduler&) = delete;

    template<class F>
    auto submit(F&& fn, Priority priority = Priority::normal) {
        using Result = std::invoke_result_t<std::decay_t<F>&>;
        auto task = std::make_shared<std::packaged_task<Result()>>(std::forward<F>(fn));
        auto result = task->get_future();
        enqueue([task] { (*task)(); }, priority);
        return result;
    }

    // Call from outside the pool. Includes tasks submitted by other tasks.
    void wait_idle() const;
    std::size_t steals() const { return steals_.load(); }

private:
    using Job = std::function<void()>;
    struct Queue {
        std::mutex mutex;
        std::deque<Job> high, normal;
    };

    void enqueue(Job job, Priority priority);
    Job take(std::size_t worker);
    void run(std::size_t worker);
    void stop();

    std::vector<Queue> queues_;
    std::vector<std::thread> threads_;
    std::atomic<std::size_t> next_{0};
    std::atomic<std::size_t> pending_{0};
    std::atomic<std::size_t> epoch_{0};
    std::atomic<std::size_t> steals_{0};
    std::atomic<bool> stopping_{false};
};

} // namespace coreflow
