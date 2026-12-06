#pragma once

#include "../core/Feature.h"

// A compact quest tracker in the style of the Guild Wars 2 objectives panel: the quest title, how far the objectives
// have got, and the objectives themselves.
class QuestTracker : public Panel {
public:
    static QuestTracker& Instance()
    {
        static QuestTracker instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Quest Tracker"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_SCROLL; }

    struct Options {
        bool visible = true;
        bool lock_move = false;
        float width = 290.f;
        float text_scale = 1.f;
        float background_opacity = 0.62f;
        bool hide_without_quest = true;
        bool show_marker_icon = true;
        bool show_location = true;
        bool show_progress = true;
        bool show_distance = true;
        int completed_objectives = 1; // 0 show, 1 dimmed, 2 hide
        bool collapsed = false;
        bool double_click_to_travel = true;
    };

    // The navigation line tells the tracker how far the quest marker is, when it knows.
    using DistanceProvider = std::function<bool(float& distance)>;
    static void SetDistanceProvider(DistanceProvider provider);

    void Init() override;
    void Update(float delta) override;
    void Draw(IDirect3DDevice9*) override;
    void Shutdown() override;

private:
    void DrawPage();
};
