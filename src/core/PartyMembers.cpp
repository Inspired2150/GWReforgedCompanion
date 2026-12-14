#include "Common.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/Context/WorldContext.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Hero.h>
#include <GWCA/GameEntities/Party.h>
#include <GWCA/GameEntities/Player.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/PartyMgr.h>
#include <GWCA/Managers/PlayerMgr.h>

#include "PartyMembers.h"
#include "Textures.h"

namespace Party {
    int MoraleOf(const uint32_t agent_id)
    {
        const auto world = GW::GetWorldContext();
        if (!world || !agent_id) {
            return 100;
        }
        uint32_t morale = 0;
        for (const auto& link : world->party_morale_related) {
            if (link.party_member_info && link.party_member_info->agent_id == agent_id) {
                morale = link.party_member_info->morale;
                break;
            }
        }
        if (!morale && agent_id == GW::Agents::GetControlledCharacterId()) {
            morale = world->morale;
        }
        return morale >= 40 && morale <= 110 ? static_cast<int>(morale) : 100;
    }

    std::vector<Member> Members()
    {
        std::vector<Member> members;
        const auto self = GW::Agents::GetControlledCharacter();
        const auto party = GW::PartyMgr::GetPartyInfo();
        if (!self) {
            return members;
        }
        members.push_back({self->agent_id, GW::Constants::HeroID::NoHero, static_cast<uint32_t>(self->primary)});
        if (party) {
            const auto player = GW::PlayerMgr::GetPlayerByID(self->login_number);
            for (const auto& hero : party->heroes) {
                if (player && hero.owner_player_id == self->login_number && members.size() < 8) {
                    const auto agent = GW::Agents::GetAgentByID(hero.agent_id);
                    const auto living = agent ? agent->GetAsAgentLiving() : nullptr;
                    members.push_back({hero.agent_id, hero.hero_id, living ? static_cast<uint32_t>(living->primary) : 0u});
                }
            }
        }
        return members;
    }

    // A hero's name. They never change, so they are listed by the game's numbering of heroes; only a mercenary's is the
    // one you gave it, which the game keeps with the hero (for the others that space holds left-overs).
    std::string HeroName(const GW::Constants::HeroID id, const GW::HeroInfo* info)
    {
        static constexpr const char* names[] = {"", "Norgu", "Goren", "Tahlkora", "Master of Whispers", "Acolyte Jin", "Koss", "Dunkoro", "Acolyte Sousuke", "Melonni", "Zhed Shadowhoof",
                                                "General Morgahn", "Margrid the Sly", "Zenmai", "Olias", "Razah", "M.O.X.", "Keiran Thackeray", "Jora", "Pyre Fierceshot", "Anton", "Livia", "Hayda", "Kahmu",
                                                "Gwen", "Xandra", "Vekk", "Ogden Stonehealer", "", "", "", "", "", "", "", "", "Miku", "Zei Ri", "Devona", "Ghost of Althea"};
        const auto number = static_cast<size_t>(id);
        if (number < std::size(names) && *names[number]) {
            return names[number];
        }
        if (info) {
            const auto length = wcsnlen(info->name, std::size(info->name));
            const bool plain = length && std::all_of(info->name, info->name + length, [](const wchar_t c) { return c >= 32 && c < 0x250; });
            if (plain) {
                char text[64] = {};
                WideCharToMultiByte(CP_UTF8, 0, info->name, static_cast<int>(length), text, sizeof(text) - 1, nullptr, nullptr);
                return text;
            }
        }
        return "Mercenary";
    }

    IDirect3DTexture9** PortraitOf(const Member& member)
    {
        const bool hero_portrait = (static_cast<uint32_t>(member.hero_id) >= 1 && static_cast<uint32_t>(member.hero_id) <= 27) || (static_cast<uint32_t>(member.hero_id) >= 36 && static_cast<uint32_t>(member.hero_id) <= 39);
        if (member.hero_id != GW::Constants::HeroID::NoHero) {
            return hero_portrait ? Textures::FromAsset(std::format("gw1/hero_portraits/{:02}.png", static_cast<uint32_t>(member.hero_id))) : nullptr;
        }
        return member.profession ? Textures::FromAsset(std::format("gw1/profession_portraits/{:02}.png", member.profession)) : nullptr;
    }
} // namespace Party
