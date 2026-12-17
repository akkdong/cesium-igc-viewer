#include "core/TaskProcessor.hpp"

#include <algorithm>

ThreadPoolTaskProcessor::ThreadPoolTaskProcessor(size_t threadCount) {
    if (threadCount == 0) {
        const unsigned int hw = std::thread::hardware_concurrency();
        threadCount = std::max<size_t>(4, hw > 1 ? hw - 1 : 4);
    }

    _workers.reserve(threadCount);
    for (size_t i = 0; i < threadCount; ++i) {
        _workers.emplace_back([this]() {
            while (true) {
                std::function<void()> task;
                {
                    std::unique_lock<std::mutex> lock(_mutex);
                    _cv.wait(lock, [this]() { return _stop || !_tasks.empty(); });
                    if (_stop && _tasks.empty()) {
                        return;
                    }
                    task = std::move(_tasks.front());
                    _tasks.pop();
                }
                if (task) {
                    task();
                }
            }
        });
    }
}

ThreadPoolTaskProcessor::~ThreadPoolTaskProcessor() {
    {
        std::lock_guard<std::mutex> lock(_mutex);
        _stop = true;
    }
    _cv.notify_all();
    for (auto& worker : _workers) {
        if (worker.joinable()) {
            worker.join();
        }
    }
}

void ThreadPoolTaskProcessor::startTask(std::function<void()> f) {
    {
        std::lock_guard<std::mutex> lock(_mutex);
        if (_stop) {
            return;
        }
        _tasks.push(std::move(f));
    }
    _cv.notify_one();
}
