#pragma once

#include <cstdarg>

// A tiny file logger. Everything goes to log.txt in the data folder, which starts fresh on every load.
namespace Log {
    void Start(const wchar_t* path);
    void Stop();

    void Log(const char* format, ...);
    void LogW(const wchar_t* format, ...);
} // namespace Log
