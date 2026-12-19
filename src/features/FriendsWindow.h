#pragma once

#include "../core/Feature.h"
#include "../core/WindowLook.h"

// The friends list in the manner of Guild Wars 2's Contacts window, in place of the game's Friends window (N): your
// status, your friends with where they are, and your ignore list. It is up while the game's own window is, which is
// kept out of sight meanwhile, so every way of opening and closing that one works for this one.
class FriendsWindow : public Feature {
public:
    static FriendsWindow& Instance()
    {
        static FriendsWindow instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Friends Window"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_USER_FRIENDS; }

    struct Options {
        bool replace = true;   // the game's Friends window is this one
        float x = 0.3f;        // where it is, as a part of the screen
        float y = 0.12f;
        float size = 0.9f;
        float width = 560.f;   // in the window's own units
        float height = 580.f;
        WindowLook look;
    };

    void Init() override;
    void Update(float delta) override;
    void Draw(IDirect3DDevice9* device) override;
    void Shutdown() override;

private:
    void DrawSettings();
};
