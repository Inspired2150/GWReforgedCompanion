#pragma once

#include "../core/Feature.h"

class CombatText : public Feature {
public:
    static CombatText& Instance()
    {
        static CombatText instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Combat Text"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_FONT; }
    [[nodiscard]] bool HideOnWorldMap() const override { return true; }
    struct Options {
        bool incoming = true;
        bool outgoing = true;
        bool healing = true;
        bool critical = true;
        bool blocks = true;
        float size = 1.f;
        float lifetime = .44f;
        bool short_flashes = false;
    };
    void Init() override;
    void Draw(IDirect3DDevice9*) override;
    void Shutdown() override;
};
