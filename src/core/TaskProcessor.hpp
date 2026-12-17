#pragma once

#include <CesiumAsync/ITaskProcessor.h>

#include <condition_variable>
#include <functional>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

class ThreadPoolTaskProcessor final : public CesiumAsync::ITaskProcessor {
public:
    explicit ThreadPoolTaskProcessor(size_t threadCount = 0);
    ~ThreadPoolTaskProcessor() override;

    ThreadPoolTaskProcessor(const ThreadPoolTaskProcessor&) = delete;
    ThreadPoolTaskProcessor& operator=(const ThreadPoolTaskProcessor&) = delete;

    void startTask(std::function<void()> f) override;

private:
    std::vector<std::thread> _workers;
    std::queue<std::function<void()>> _tasks;
    std::mutex _mutex;
    std::condition_variable _cv;
    bool _stop = false;
};
