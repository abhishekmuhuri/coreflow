#pragma once

#include "coreflow/scheduler.hpp"

#include <initializer_list>

namespace coreflow {

class TaskGraph {
public:
    using Id = std::size_t;

    // Dependencies must already exist, so a cycle can't be added.
    Id add(std::function<void()> work, std::initializer_list<Id> after = {});
    void run(Scheduler& pool) const;

private:
    struct Node {
        std::function<void()> work;
        std::vector<Id> children;
        std::size_t parents;
    };
    std::vector<Node> nodes_;
};

} // namespace coreflow
