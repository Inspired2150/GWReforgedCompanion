#pragma once

#include "../core/Feature.h"

class Nameplates : public Feature {
public:
    static Nameplates& Instance()
    {
        static Nameplates instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Nameplates"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_CROSSHAIRS; }
    [[nodiscard]] bool HideOnWorldMap() const override { return true; }
    void Init() override;
    void Update(float delta) override;
    void Draw(IDirect3DDevice9*) override;
    bool WndProc(UINT message, WPARAM wparam, LPARAM lparam) override;
    void Shutdown() override;
};
