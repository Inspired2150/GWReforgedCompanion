#pragma once
#include "../core/Feature.h"

class ChatPane final : public Feature
{
  public:
    static ChatPane &Instance()
    {
        static ChatPane pane;
        return pane;
    }

    struct Tab
    {
        std::string name = "New tab";
        unsigned channels = 0xffff;
        bool flash = true;
    };
    struct Options
    {
        bool enabled = true;
        bool collapsed = false;
        float width = 550, height = 266;
        int size = 2, fade = 1;
        bool timestamps = false, tags = false, shadows = true, recent = true;
        std::vector<Tab> tabs;
        int selected = 0;
        bool style_dialogue = true;
        bool style_notifications = true;
    };
    const char *Name() const override { return "Chat"; }
    const char *Icon() const override { return ICON_FA_COMMENTS; }
    void Init() override;
    void Update(float) override;
    void Draw(IDirect3DDevice9 *) override;
    void Shutdown() override;
    bool WndProc(UINT, WPARAM, LPARAM) override;
};
