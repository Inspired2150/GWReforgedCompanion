#pragma once

// Something GW Companion does: a panel on screen, a bar, a meter. Features are registered once at start-up and
// are driven by the host every frame.
class Feature {
public:
    virtual ~Feature() = default;

    [[nodiscard]] virtual const char* Name() const = 0;
    [[nodiscard]] virtual const char* Icon() const { return ""; }

    // Called once, after the game is up and the settings registry exists. Register settings here.
    virtual void Init() {}
    // Called on the game thread, every game frame.
    virtual void Update(float delta_seconds) { (void)delta_seconds; }
    // Called on the render thread inside an ImGui frame, only while the game interface is showing.
    virtual void Draw(IDirect3DDevice9* device) { (void)device; }
    // Called every game frame of a PvP match, in place of Update and Draw: puts back whatever of the game's was changed.
    virtual void Suspend() {}
    // Called just before the host shuts down.
    virtual void Shutdown() {}
    // True for what should step aside while the world map is open, leaving it to the map's own overlays.
    [[nodiscard]] virtual bool HideOnWorldMap() const { return false; }
    // Window messages. Return true to swallow the message.
    virtual bool WndProc(UINT message, WPARAM wparam, LPARAM lparam)
    {
        (void)message;
        (void)wparam;
        (void)lparam;
        return false;
    }
};

namespace Features {
    // Whether the features that step aside do so while the world map is open (a setting of World Completion)
    bool HidesForWorldMap();
    void Add(Feature* feature);
    const std::vector<Feature*>& All();
} // namespace Features

// A feature that lives in a window of its own on the screen.
class Panel : public Feature {
public:
    bool visible = true;
    bool lock_move = false;

    // Flags for a window that only draws its own contents (no title bar, no scroll bars).
    [[nodiscard]] ImGuiWindowFlags WindowFlags(ImGuiWindowFlags extra = 0) const
    {
        auto flags = extra | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoCollapse;
        if (lock_move) {
            flags |= ImGuiWindowFlags_NoMove;
        }
        return flags;
    }
};
