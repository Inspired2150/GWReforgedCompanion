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

namespace {
    std::mutex pass_mutex;
    ImVec4 pass_areas[2]{};
    ImVec2 pass_rest{};
    ULONGLONG pass_until = 0;
    bool passing = false;
} // namespace

void Input::PassDrags(const ImVec2& min1, const ImVec2& max1, const ImVec2& min2, const ImVec2& max2, const ImVec2& rest)
{
    std::scoped_lock lock(pass_mutex);
    pass_areas[0] = {min1.x, min1.y, max1.x, max1.y};
    pass_areas[1] = {min2.x, min2.y, max2.x, max2.y};
    pass_rest = rest;
    pass_until = GetTickCount64() + 150;
}

bool Input::PassedDrag(const UINT message, const WPARAM wparam, const LPARAM lparam, LPARAM& after)
{
    after = -1;
    std::scoped_lock lock(pass_mutex);
    if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK) {
        const auto x = static_cast<float>(static_cast<short>(LOWORD(lparam)));
        const auto y = static_cast<float>(static_cast<short>(HIWORD(lparam)));
        passing = GetTickCount64() < pass_until && std::ranges::any_of(pass_areas, [x, y](const ImVec4& area) { return x >= area.x && x < area.z && y >= area.y && y < area.w; });
        return passing;
    }
    if (!passing || (message != WM_MOUSEMOVE && message != WM_LBUTTONUP)) {
        return false;
    }
    if (message == WM_LBUTTONUP || !(wparam & MK_LBUTTON)) {
        passing = false;
        after = MAKELPARAM(static_cast<short>(std::lround(pass_rest.x)), static_cast<short>(std::lround(pass_rest.y)));
    }
    return true;
}
