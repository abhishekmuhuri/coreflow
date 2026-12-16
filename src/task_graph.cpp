#include "coreflow/task_graph.hpp"

#include <exception>
#include <stdexcept>

namespace coreflow {

TaskGraph::Id TaskGraph::add(std::function<void()> work, std::initializer_list<Id> after) {
    const Id id = nodes_.size();
    for (Id parent : after) {
        if (parent >= id) throw std::out_of_range("unknown dependency");
    }

    nodes_.push_back({std::move(work), {}, after.size()});
    for (Id parent : after) nodes_[parent].children.push_back(id);
    return id;
}

void TaskGraph::run(Scheduler& pool) const {
    std::vector<std::atomic<std::size_t>> remaining(nodes_.size());
    for (Id i = 0; i < nodes_.size(); ++i) remaining[i] = nodes_[i].parents;

    std::exception_ptr failure;
    std::once_flag first_error;
    std::function<void(Id)> schedule = [&](Id id) {
        pool.submit([&, id] {
            try {
                nodes_[id].work();
                // The last parent to finish releases the child. No worker waits.
                for (Id child : nodes_[id].children) {
                    if (--remaining[child] == 0) schedule(child);
                }
            } catch (...) {
                std::call_once(first_error, [&] { failure = std::current_exception(); });
            }
        });
    };

    try {
        for (Id i = 0; i < nodes_.size(); ++i) {
            if (nodes_[i].parents == 0) schedule(i);
        }
    } catch (...) {
        pool.wait_idle();
        throw;
    }
    pool.wait_idle();
    if (failure) std::rethrow_exception(failure);
}

} // namespace coreflow
