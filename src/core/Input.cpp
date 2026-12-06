#include "Common.h"

#include "Input.h"

namespace {
    std::mutex mutex;
    bool pending = false;
    ImVec2 pending_position{};
    ULONGLONG pending_since = 0;
} // namespace

void Input::PostRightClick(const ImVec2& position)
{
    std::scoped_lock lock(mutex);
    pending = true;
    pending_position = position;
    pending_since = GetTickCount64();
}

bool Input::ConsumeRightClickIn(const ImVec2& min, const ImVec2& max, ImVec2* position)
{
    std::scoped_lock lock(mutex);
    if (!pending) {
        return false;
    }
    if (GetTickCount64() - pending_since > 400) {
        pending = false;
        return false;
    }
    if (pending_position.x < min.x || pending_position.x > max.x || pending_position.y < min.y || pending_position.y > max.y) {
        return false;
    }
    pending = false;
    if (position) {
        *position = pending_position;
    }
    return true;
}
