#include "Common.h"

#include <share.h>

namespace {
    FILE* log_file = nullptr;
    std::mutex log_mutex;

    void Line(const char* text)
    {
        std::scoped_lock lock(log_mutex);
        if (!log_file) {
            return;
        }
        SYSTEMTIME now;
        GetLocalTime(&now);
        fprintf(log_file, "[%02d:%02d:%02d.%03d] %s\n", now.wHour, now.wMinute, now.wSecond, now.wMilliseconds, text);
        fflush(log_file);
    }
} // namespace

void Log::Start(const wchar_t* path)
{
    std::scoped_lock lock(log_mutex);
    if (log_file) {
        return;
    }
    // shared, so the log can be read while the game is running
    log_file = _wfsopen(path, L"w", _SH_DENYNO);
}

void Log::Stop()
{
    std::scoped_lock lock(log_mutex);
    if (log_file) {
        fclose(log_file);
        log_file = nullptr;
    }
}

void Log::Log(const char* format, ...)
{
    char buffer[2048];
    va_list args;
    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    Line(buffer);
}

void Log::LogW(const wchar_t* format, ...)
{
    wchar_t wide[2048];
    va_list args;
    va_start(args, format);
    _vsnwprintf_s(wide, _countof(wide), _TRUNCATE, format, args);
    va_end(args);
    char utf8[4096];
    const auto length = WideCharToMultiByte(CP_UTF8, 0, wide, -1, utf8, sizeof(utf8), nullptr, nullptr);
    if (length > 0) {
        Line(utf8);
    }
}
