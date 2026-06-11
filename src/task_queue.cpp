/**
 * @file task_queue.cpp
 *
 * TaskQueue is a fully templated class; all logic lives in task_queue.hpp.
 * This translation unit exists so the build system has a concrete .cpp to
 * compile for the static library, and to house any future non-template
 * utility functions related to queuing.
 */

#include "task_queue.hpp"
#include <functional>

// Explicit instantiation of the most common specialisation used by ThreadPool,
// so the linker can find it when link-time optimisation is disabled.
template class tpool::TaskQueue<std::function<void()>>;
