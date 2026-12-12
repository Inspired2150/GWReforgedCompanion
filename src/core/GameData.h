#pragma once

#include <GWCA/Constants/Constants.h>

#include "EncString.h"

namespace GW {
    struct AgentLiving;
}

// Small lookups about the game that several features share.
namespace GameData {
    // Loads the remembered maximum health of party members and NPCs, importing toolbox's health log the first time.
    void Init();
    // Saves the health cache when it changed, at most every few seconds.
    void Update();

    // The icon of a skill, read from the game archive. Empty until it has been decoded.
    IDirect3DTexture9** SkillIcon(GW::Constants::SkillID skill_id);

    // Names come from the game and are decoded in the background; the string is empty until then.
    EncString* SkillName(GW::Constants::SkillID skill_id);
    EncString* MapName(GW::Constants::MapID map_id);

    // The color a profession is shown in, and its icon (from the assets folder; empty if the art is not installed).
    Color ProfessionColor(GW::Constants::Profession profession);
    IDirect3DTexture9** ProfessionIcon(GW::Constants::Profession profession);

    // Heroes' maximum health as worked out from what they wear, by agent id. It stands in where the game's own figure is
    // out of date (in towns) or missing. Each call replaces the last.
    void SetWorkedOutHp(std::unordered_map<uint32_t, uint32_t> by_agent);
    // Maximum health, or 0 when the game does not tell us.
    uint32_t MaxHp(const GW::AgentLiving* agent);

    // Whether a foe is a boss: the game marks some (its boss glow), and the rest are told by their health, which for a boss is several times what
    // a foe of its level has (20 points a level, and 80 more).
    bool IsBoss(const GW::AgentLiving* agent);

    // 1234 -> "1.23 k"
    void FormatValue(char* buffer, size_t size, float value);

    void Shutdown();
} // namespace GameData
