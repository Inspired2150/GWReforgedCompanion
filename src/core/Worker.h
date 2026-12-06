#pragma once

// One background thread for work that must not run on the game or render thread: reading the game archive,
// decoding images.
namespace Worker {
    void Enqueue(std::function<void()> task);
    void Shutdown();
} // namespace Worker
