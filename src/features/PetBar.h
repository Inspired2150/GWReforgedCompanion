#pragma once

#include "../core/Feature.h"

// Your own pet, above the left half of the action bar, in the manner of Guild Wars 2's ranger pet panel: its three
// behaviours as buttons (fight, guard, avoid combat), its health and its portrait. Only your pet gets one, however
// many pets are in the party.
class PetBar : public Panel {
public:
    static PetBar& Instance()
    {
        static PetBar instance;
        return instance;
    }

    [[nodiscard]] const char* Name() const override { return "Pet Bar"; }
    [[nodiscard]] const char* Icon() const override { return ICON_FA_PAW; }

    struct Options {
        bool visible = true;
        bool gw2_portraits = true;   // the Guild Wars 2 pet that looks most like yours, in the portrait
        bool hide_unit_frame = true; // your pet needs no frame among the party's while this shows
        float raise = 0.f;           // further above the energy diamonds
    };

    void Init() override;
    void Draw(IDirect3DDevice9*) override;
    [[nodiscard]] bool HideOnWorldMap() const override { return true; }

    // Whether the pet bar is showing your pet, so that the unit frames can leave it out
    static bool ReplacesUnitFrame();

private:
    void DrawPage();
};
