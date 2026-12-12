#include "Common.h"

#include "Input.h"

#include <mutex>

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

namespace {
    std::mutex remap_mutex;
    ImVec2 remap_min{}, remap_max{}, remap_as{};
    ULONGLONG remap_until = 0;
    bool remapping = false;
    ImVec2 remap_press{}; // where the drag began
    ImVec2 remap_start{}; // and where the game was told it did
} // namespace

void Input::RemapDrag(const ImVec2& min, const ImVec2& max, const ImVec2& as_if)
{
    std::scoped_lock lock(remap_mutex);
    remap_min = min;
    remap_max = max;
    remap_as = as_if;
    remap_until = GetTickCount64() + 150;
}

bool Input::RemappedDrag(const UINT message, const WPARAM wparam, const LPARAM lparam, LPARAM& told)
{
    std::scoped_lock lock(remap_mutex);
    const ImVec2 at{static_cast<float>(static_cast<short>(LOWORD(lparam))), static_cast<float>(static_cast<short>(HIWORD(lparam)))};
    if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) {
        if (GetTickCount64() >= remap_until || at.x < remap_min.x || at.x >= remap_max.x || at.y < remap_min.y || at.y >= remap_max.y) {
            return false;
        }
        remapping = true;
        remap_press = at;
        remap_start = remap_as;
    }
    else if (!remapping || (message != WM_MOUSEMOVE && message != WM_LBUTTONUP)) {
        return false;
    }
    else if (message == WM_MOUSEMOVE && !(wparam & MK_LBUTTON)) {
        remapping = false; // the button was let go of where we did not hear of it
        return false;
    }
    if (message == WM_LBUTTONUP) {
        remapping = false;
    }
    const auto x = static_cast<short>(std::lround(remap_start.x + at.x - remap_press.x));
    const auto y = static_cast<short>(std::lround(remap_start.y + at.y - remap_press.y));
    told = MAKELPARAM(x, y);
    return true;
}
