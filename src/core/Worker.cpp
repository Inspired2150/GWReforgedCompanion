#include "Common.h"

#include <condition_variable>
#include <deque>

#include "Worker.h"

namespace {
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<std::function<void()>> tasks;
    std::thread thread;
    bool stopping = false;

    bool Run(const std::function<void()>& task)
    {
        __try {
            task();
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    void Loop()
    {
        for (;;) {
            std::function<void()> task;
            {
                std::unique_lock lock(mutex);
                wake.wait(lock, [] { return stopping || !tasks.empty(); });
                if (tasks.empty()) {
                    return; // stopping, and nothing left to do
                }
                task = std::move(tasks.front());
                tasks.pop_front();
            }
            if (!Run(task)) {
                Log::Log("a background task failed");
            }
        }
    }
} // namespace

void Worker::Enqueue(std::function<void()> task)
{
    std::scoped_lock lock(mutex);
    if (stopping) {
        return;
    }
    if (!thread.joinable()) {
        thread = std::thread(Loop);
    }
    tasks.push_back(std::move(task));
    wake.notify_one();
}

void Worker::Shutdown()
{
    {
        std::scoped_lock lock(mutex);
        stopping = true;
        tasks.clear();
    }
    wake.notify_all();
    if (thread.joinable()) {
        thread.join();
    }
}
