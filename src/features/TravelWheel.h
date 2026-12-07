#pragma once

#include "../core/Feature.h"

// Fast travel in a wheel, like Guild Wars 2's: hold the key, move towards a city, let go.
class TravelWheel : public Feature {
public:
    static TravelWheel& Instance()
    {
        static TravelWheel instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Fast Travel"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_MAP_MARKER_ALT; }

    static constexpr size_t MOST = 12; // places the wheel has room for

    struct Options {
        bool enabled = true;
        uint32_t key = 'T';
        float size = 1.f;
        bool dim = true; // darken the screen a little while the wheel is open
        // map numbers, clockwise from the top. Places you have not discovered stay off the wheel.
        std::vector<uint32_t> places;
    };

    void Init() override;
    void Draw(IDirect3DDevice9*) override;
    void Shutdown() override;
    bool WndProc(UINT message, WPARAM wparam, LPARAM lparam) override;

private:
    void DrawPage();
};
