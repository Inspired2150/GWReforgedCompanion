#pragma once

#include "Common.h"

#include <GWCA/Constants/Constants.h>

namespace GW {
    struct HeroInfo;
}

// Who is in your party that you can dress and arm: you and your own heroes, as the Hero window's tabs show them
namespace Party {
    struct Member {
        uint32_t agent_id = 0;
        GW::Constants::HeroID hero_id = GW::Constants::HeroID::NoHero;
        uint32_t profession = 0;
    };

    // You first, then your heroes; eight at most
    std::vector<Member> Members();
    std::string HeroName(GW::Constants::HeroID id, const GW::HeroInfo* info);
    // A hero's own face, or for you the face of your profession; null while there is none
    IDirect3DTexture9** PortraitOf(const Member& member);
    // Morale in percent: 100 is neither, under it is death penalty, over it a morale boost. 100 where none is listed.
    int MoraleOf(uint32_t agent_id);
}
