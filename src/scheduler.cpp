#include "coreflow/scheduler.hpp"

#include <cerrno>
#include <stdexcept>
#include <system_error>

#ifdef __linux__
#include <pthread.h>
#include <sched.h>
#endif

namespace {
void pin(std::thread& thread, std::size_t index) {
#ifdef __linux__
    cpu_set_t allowed;
    if (sched_getaffinity(0, sizeof(allowed), &allowed) != 0)
        throw std::system_error(errno, std::generic_category(), "sched_getaffinity");

    // Containers can have a non-contiguous set of CPUs.
    index %= CPU_COUNT(&allowed);
    for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
        if (!CPU_ISSET(cpu, &allowed)) continue;
        if (index-- != 0) continue;

        cpu_set_t target;
        CPU_ZERO(&target);
        CPU_SET(cpu, &target);
        int error = pthread_setaffinity_np(thread.native_handle(), sizeof(target), &target);
        if (error) throw std::system_error(error, std::generic_category(), "pin worker");
        return;
    }
#else
    (void)thread;
    (void)index;
    throw std::runtime_error("CPU pinning requires Linux");
#endif
}
} // namespace

namespace coreflow {

Scheduler::Scheduler(std::size_t workers, Policy policy, bool pin_threads)
    : queues_(policy == Policy::shared_queue ? 1 : workers) {
    if (workers == 0) throw std::invalid_argument("need at least one worker");

    threads_.reserve(workers);
    try {
        for (std::size_t i = 0; i < workers; ++i) {
            threads_.emplace_back([this, i] { run(i); });
            if (pin_threads) pin(threads_.back(), i);
        }
    } catch (...) {
        stop();
        throw;
    }
}

Scheduler::~Scheduler() {
    wait_idle();
    stop();
}

void Scheduler::stop() {
    stopping_ = true;
    ++epoch_;
    epoch_.notify_all();
    for (auto& thread : threads_) thread.join();
}

void Scheduler::enqueue(Job job, Priority priority) {
    auto& queue = queues_[next_.fetch_add(1, std::memory_order_relaxed) % queues_.size()];
    {
        std::lock_guard lock(queue.mutex);
        auto& jobs = priority == Priority::high ? queue.high : queue.normal;
        jobs.push_back(std::move(job));
        ++pending_;
    }
    ++epoch_;
    epoch_.notify_one();
}

Scheduler::Job Scheduler::take(std::size_t worker) {
    for (std::size_t offset = 0; offset < queues_.size(); ++offset) {
        auto& queue = queues_[(worker + offset) % queues_.size()];
        std::lock_guard lock(queue.mutex);
        auto& jobs = queue.high.empty() ? queue.normal : queue.high;
        if (jobs.empty()) continue;

        // Keep recently submitted work local. Thieves take the oldest job.
        if (offset == 0 && queues_.size() > 1) {
            Job job = std::move(jobs.back());
            jobs.pop_back();
            return job;
        }
        if (offset != 0) ++steals_;
        Job job = std::move(jobs.front());
        jobs.pop_front();
        return job;
    }
    return {};
}

void Scheduler::run(std::size_t worker) {
    for (;;) {
        // Snapshot before scanning so a submission between scan and sleep wakes us.
        const auto seen = epoch_.load();
        if (stopping_) return;
        auto job = take(worker);
        if (!job) {
            epoch_.wait(seen);
            continue;
        }

        job();
        job = {};
        if (--pending_ == 0) pending_.notify_all();
    }
}

void Scheduler::wait_idle() const {
    auto count = pending_.load();
    while (count != 0) {
        pending_.wait(count);
        count = pending_.load();
    }
}

} // namespace coreflow
