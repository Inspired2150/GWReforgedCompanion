#include "Common.h"

#include <imgui_internal.h>

#include "Settings.h"
#include "WindowKeeper.h"

// not in the anonymous namespace: the settings reader needs these types to have names it can see
namespace window_keeper {
    struct Placement {
        float x = 0.f;
        float y = 0.f;
        float width = 0.f;
        float height = 0.f;
    };

    struct Layout {
        int width = 0; // the screen size these positions belong to
        int height = 0;
        uint32_t used = 0; // higher is more recent
        std::map<std::string, Placement> windows;
    };

    struct Store {
        std::vector<Layout> layouts;
    };
} // namespace window_keeper

namespace {
    using window_keeper::Layout;

    constexpr size_t MAX_LAYOUTS = 8;
    constexpr int SETTLED_FRAMES = 90; // a size has to last this long before its positions are remembered

    window_keeper::Store store;
    int screen_width = 0;
    int screen_height = 0;
    int settled = 0;
    uint32_t generation = 0;
    std::map<ImGuiID, uint32_t> placed; // the screen size change each window has already been put in place for

    Layout* Find(const int width, const int height)
    {
        for (auto& layout : store.layouts) {
            if (layout.width == width && layout.height == height) {
                return &layout;
            }
        }
        return nullptr;
    }

    uint32_t NextUse()
    {
        uint32_t highest = 0;
        for (const auto& layout : store.layouts) {
            highest = std::max(highest, layout.used);
        }
        return highest + 1;
    }

    Layout& Current()
    {
        if (const auto found = Find(screen_width, screen_height)) {
            return *found;
        }
        if (store.layouts.size() >= MAX_LAYOUTS) {
            store.layouts.erase(std::ranges::min_element(store.layouts, {}, &Layout::used));
        }
        store.layouts.push_back({screen_width, screen_height, NextUse(), {}});
        return store.layouts.back();
    }

    // Keeps the distance to the nearer edge, or to the middle for something near the middle
    float Carry(const float position, const float extent, const float from_screen, const float to_screen)
    {
        const auto centre = position + extent / 2.f;
        if (centre < from_screen / 3.f) {
            return position;
        }
        if (centre > from_screen * 2.f / 3.f) {
            return to_screen - (from_screen - position);
        }
        return to_screen / 2.f + (position - from_screen / 2.f);
    }

    bool Target(const char* name, ImVec2& out)
    {
        if (const auto layout = Find(screen_width, screen_height)) {
            if (const auto found = layout->windows.find(name); found != layout->windows.end()) {
                out = {found->second.x, found->second.y};
                return true;
            }
        }
        // a size we have not seen: carry the position over from the largest screen we know it on
        const Layout* largest = nullptr;
        for (const auto& layout : store.layouts) {
            if (layout.windows.contains(name) && (!largest || layout.width * layout.height > largest->width * largest->height)) {
                largest = &layout;
            }
        }
        if (!largest) {
            return false;
        }
        const auto& from = largest->windows.at(name);
        out.x = Carry(from.x, from.width, static_cast<float>(largest->width), static_cast<float>(screen_width));
        out.y = Carry(from.y, from.height, static_cast<float>(largest->height), static_cast<float>(screen_height));
        return true;
    }

    bool Tracked(const ImGuiWindow* window)
    {
        constexpr auto skipped = ImGuiWindowFlags_ChildWindow | ImGuiWindowFlags_Tooltip | ImGuiWindowFlags_Popup | ImGuiWindowFlags_NoSavedSettings;
        return window->WasActive && window->Active && !window->IsFallbackWindow && !(window->Flags & skipped);
    }
} // namespace

void WindowKeeper::Init()
{
    Settings::Register("Window layouts", &store);
}

void WindowKeeper::Update()
{
    const auto display = ImGui::GetIO().DisplaySize;
    const auto width = static_cast<int>(display.x);
    const auto height = static_cast<int>(display.y);
    if (width < 640 || height < 400) {
        return; // minimised or mid-switch; nothing worth remembering
    }
    if (width != screen_width || height != screen_height) {
        screen_width = width;
        screen_height = height;
        settled = 0;
        generation++;
        Log::Log("screen is %d x %d", width, height);
    }
    else if (settled <= SETTLED_FRAMES) {
        settled++;
    }

    Layout* remember = nullptr;
    if (settled >= SETTLED_FRAMES) {
        remember = &Current();
        if (settled == SETTLED_FRAMES) {
            remember->used = NextUse();
        }
    }

    for (const auto window : ImGui::GetCurrentContext()->Windows) {
        if (!Tracked(window)) {
            continue;
        }
        auto& done = placed[window->ID];
        if (done != generation) {
            done = generation;
            if (ImVec2 target; Target(window->Name, target)) {
                ImGui::SetWindowPos(window, target, ImGuiCond_Always);
            }
        }
        else if (remember) {
            remember->windows[window->Name] = {window->Pos.x, window->Pos.y, window->SizeFull.x, window->SizeFull.y};
        }
    }
}
