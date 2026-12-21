#include "../core/Common.h"
#include "../core/GameTooltip.h"
#include "../ui/TextSizes.h"
#include "../core/GwTooltip.h"
#include "../core/PartyMembers.h"
#include "MenuBar.h"

#include <fstream>
#include <set>

#include <glaze/glaze.hpp>

#include <GWCA/Constants/Skills.h>
#include <GWCA/Context/WorldContext.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Hero.h>
#include <GWCA/GameEntities/Party.h>
#include <GWCA/GameEntities/Player.h>
#include <GWCA/GameEntities/Skill.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/EffectMgr.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/PartyMgr.h>
#include <GWCA/Managers/PlayerMgr.h>
#include <GWCA/Managers/SkillbarMgr.h>

#include "../core/EncString.h"
#include "../core/GameData.h"
#include "../core/Paths.h"
#include "../core/Settings.h"
#include "../core/SkillTooltip.h"
#include "../core/Text.h"
#include "../core/Textures.h"
#include "../ui/CompanionWindow.h"
#include "../ui/EffectIcon.h"
#include "../ui/GwUi.h"
#include "PetBar.h"
#include "UnitFrames.h"

// Toolbox keeps its unit frame settings in this shape; every key is optional so a file that changes still loads.
struct ToolboxUnitFramesSettings {
    std::optional<bool> visible;
    std::optional<bool> lock_move;
    std::optional<int> style;
    std::optional<float> portrait_size;
    std::optional<float> frame_width;
    std::optional<float> frame_height;
    std::optional<float> spacing;
    std::optional<bool> show_group_1;
    std::optional<bool> show_group_2;
    std::optional<bool> show_group_3;
    std::optional<bool> show_pets;
    std::optional<bool> hide_in_outpost;
    std::optional<bool> highlight_target;
    std::optional<bool> smooth_health;
    std::optional<bool> dynamic_health_color;
    std::optional<bool> class_colors;
    std::optional<bool> show_profession_icons;
    std::optional<bool> show_names;
    std::optional<bool> show_energy;
    std::optional<float> energy_height;
    std::optional<int> health_text;
    std::optional<float> text_scale;
    std::optional<bool> show_debuffs;
    std::optional<bool> show_boons;
    std::optional<float> aura_size;
    std::optional<int> icons_per_row;
    std::optional<bool> debuff_timers;
    std::optional<std::string> background_color;
    std::optional<std::string> border_color;
    std::optional<std::string> target_color;
    std::optional<std::string> energy_color;
    std::optional<std::string> health_color;
    std::optional<bool> tint_by_profession;
    std::optional<std::string> tile_color;
    std::optional<float> tile_brightness;
    std::optional<float> tile_opacity;
    std::optional<int> cloud_pattern;
    std::optional<float> cloud_opacity;
    std::optional<float> cloud_brightness;
    std::optional<float> cloud_zoom;
    std::optional<float> cloud_offset_x;
    std::optional<float> cloud_offset_y;
    std::optional<bool> cloud_alternate;
};

namespace {
    UnitFrames::Options settings;

    ImU32 ProfessionColor(const GW::Constants::Profession profession)
    {
        const auto index = static_cast<size_t>(profession);
        return index >= 1 && index <= settings.profession_colors.size() ? settings.profession_colors[index - 1].value : GameData::ProfessionColor(profession);
    }

    ImU32 ParseToolboxColor(const std::string& text)
    {
        const auto value = static_cast<uint32_t>(strtoul(text.c_str(), nullptr, 0));
        const auto alpha = (value >> 24) & 0xFF;
        const auto red = (value >> 16) & 0xFF;
        const auto green = (value >> 8) & 0xFF;
        const auto blue = value & 0xFF;
        return (alpha << IM_COL32_A_SHIFT) | (blue << IM_COL32_B_SHIFT) | (green << IM_COL32_G_SHIFT) | red;
    }

    // Toolbox's Unit Frames settings are the same options under the same names, so a one-time import gives the same
    // frames the player already knows instead of companion's defaults.
    void ImportToolboxSettings()
    {
        const auto documents = Paths::Data().parent_path();
        const auto toolbox = documents / L"GWToolboxpp";
        std::error_code error;
        if (!std::filesystem::exists(toolbox, error)) {
            return;
        }
        std::filesystem::path source;
        for (std::filesystem::recursive_directory_iterator it(toolbox, std::filesystem::directory_options::skip_permission_denied, error), end; it != end; it.increment(error)) {
            if (error) {
                break;
            }
            if (it->is_regular_file(error) && it->path().filename() == L"Unit Frames.json") {
                source = it->path();
                break;
            }
        }
        if (source.empty()) {
            return;
        }
        std::ifstream file(source, std::ios::binary);
        if (!file) {
            return;
        }
        const std::string buffer{std::istreambuf_iterator(file), {}};
        ToolboxUnitFramesSettings document;
        if (glz::read<glz::opts{.error_on_unknown_keys = false}>(document, buffer)) {
            Log::Log("unit frames: could not read the toolbox settings");
            return;
        }
        const auto apply = [](const auto& from, auto& to) {
            if (from) {
                to = *from;
            }
        };
        apply(document.visible, settings.visible);
        apply(document.lock_move, settings.lock_move);
        apply(document.style, settings.style);
        apply(document.portrait_size, settings.portrait_size);
        apply(document.frame_width, settings.frame_width);
        apply(document.frame_height, settings.frame_height);
        apply(document.spacing, settings.spacing);
        apply(document.show_group_1, settings.show_group_1);
        apply(document.show_group_2, settings.show_group_2);
        apply(document.show_group_3, settings.show_group_3);
        apply(document.show_pets, settings.show_pets);
        apply(document.hide_in_outpost, settings.hide_in_outpost);
        apply(document.highlight_target, settings.highlight_target);
        apply(document.smooth_health, settings.smooth_health);
        apply(document.dynamic_health_color, settings.dynamic_health_color);
        apply(document.class_colors, settings.class_colors);
        apply(document.show_profession_icons, settings.show_profession_icons);
        apply(document.show_names, settings.show_names);
        apply(document.show_energy, settings.show_energy);
        apply(document.energy_height, settings.energy_height);
        apply(document.health_text, settings.health_text);
        apply(document.text_scale, settings.text_scale);
        apply(document.show_debuffs, settings.show_debuffs);
        apply(document.show_boons, settings.show_boons);
        apply(document.aura_size, settings.aura_size);
        apply(document.icons_per_row, settings.icons_per_row);
        apply(document.debuff_timers, settings.debuff_timers);
        apply(document.tint_by_profession, settings.tint_by_profession);
        apply(document.tile_brightness, settings.tile_brightness);
        apply(document.tile_opacity, settings.tile_opacity);
        apply(document.cloud_pattern, settings.cloud_pattern);
        apply(document.cloud_opacity, settings.cloud_opacity);
        apply(document.cloud_brightness, settings.cloud_brightness);
        apply(document.cloud_zoom, settings.cloud_zoom);
        apply(document.cloud_offset_x, settings.cloud_offset_x);
        apply(document.cloud_offset_y, settings.cloud_offset_y);
        apply(document.cloud_alternate, settings.cloud_alternate);
        settings.health_text = std::clamp(settings.health_text, 0, 3);
        settings.style = std::clamp(settings.style, 0, 1);
        settings.icons_per_row = std::clamp(settings.icons_per_row, 1, 16);
        const auto apply_color = [](const std::optional<std::string>& from, Colors::SettingColor& to) {
            if (from) {
                to.value = ParseToolboxColor(*from);
            }
        };
        apply_color(document.background_color, settings.background_color);
        apply_color(document.border_color, settings.border_color);
        apply_color(document.target_color, settings.target_color);
        apply_color(document.energy_color, settings.energy_color);
        apply_color(document.health_color, settings.health_color);
        apply_color(document.tile_color, settings.tile_color);
        Log::Log("unit frames: imported the toolbox settings (health text %d)", settings.health_text);
    }


    constexpr float ICON_GAP = 2.f;
    constexpr float DEBUFF_MARGIN = 5.f;
    constexpr float DRAG_THRESHOLD = 4.f;
    constexpr const char* health_text_names[] = {"None", "Percent", "Current", "Current | Percent"};

    constexpr ImU32 LEVEL_GOLD = IM_COL32(222, 193, 128, 255);
    constexpr const char* style_names[] = {"Classic", "Guild Wars 2"};

    std::map<std::wstring, std::unique_ptr<EncString>> names;
    std::unordered_map<uint32_t, float> displayed_health;
    bool dragged = false;

    struct Member {
        uint32_t agent_id = 0;
        bool is_self = false;
        uint32_t hero_id = 0;
        int group = 0; // 0 based group of four; PET_GROUP for pets
        bool is_pet = false;
        bool is_ally = false;
        bool own_hero = false;
    };

    std::set<uint32_t> expanded_hero_bars;
    std::wstring hero_bar_character;

    constexpr int PET_GROUP = 100;
    constexpr int ALLY_GROUP = 200;

    struct Aura {
        GW::Constants::SkillID skill_id;
        EffectIcon::Kind kind;
        float remaining;
        int rank = -1;
        int count = 0; // minions under this one's control
        int change = 0; // morale, percent over or under: an entry of its own, of no skill
    };

    // Three rows, as in Guild Wars 2: what is temporary, what lasts or has no timer, then what harms
    struct Auras {
        std::vector<Aura> temporary;
        std::vector<Aura> lasting;
        std::vector<Aura> harms;
    };

    constexpr size_t MAX_PER_ROW = 32;

    ImU32 Scale(const ImU32 color, const float factor)
    {
        const auto channel = [color, factor](const int shift) {
            return static_cast<ImU32>(std::clamp(static_cast<float>((color >> shift) & 0xFF) * factor, 0.f, 255.f));
        };
        return (color & IM_COL32_A_MASK) | (channel(IM_COL32_R_SHIFT) << IM_COL32_R_SHIFT) | (channel(IM_COL32_G_SHIFT) << IM_COL32_G_SHIFT) | (channel(IM_COL32_B_SHIFT) << IM_COL32_B_SHIFT);
    }

    ImU32 WithAlpha(const ImU32 color, const ImU32 alpha)
    {
        return (color & ~IM_COL32_A_MASK) | (alpha << IM_COL32_A_SHIFT);
    }

    ImU32 Grey(const ImU32 color)
    {
        const auto level = static_cast<ImU32>((((color >> IM_COL32_R_SHIFT) & 0xFF) + ((color >> IM_COL32_G_SHIFT) & 0xFF) + ((color >> IM_COL32_B_SHIFT) & 0xFF)) / 3);
        return IM_COL32(level, level, level, (color >> IM_COL32_A_SHIFT) & 0xFF);
    }

    ImU32 HealthGradient(const float fraction)
    {
        const auto red = static_cast<int>(std::clamp(2.f * (1.f - fraction), 0.f, 1.f) * 190.f + 40.f);
        const auto green = static_cast<int>(std::clamp(2.f * fraction, 0.f, 1.f) * 150.f + 50.f);
        return IM_COL32(red, green, 55, 255);
    }

    const std::string& EncodedName(const wchar_t* encoded)
    {
        static const std::string empty;
        if (!encoded || !*encoded) {
            return empty;
        }
        auto& name = names[encoded];
        if (!name) {
            name = std::make_unique<EncString>(encoded);
        }
        return name->string();
    }

    void Shadowed(ImDrawList* draw_list, const ImVec2& pos, const ImU32 color, const char* text)
    {
        draw_list->AddText({pos.x + 1.f, pos.y + 1.f}, IM_COL32(0, 0, 0, 230), text);
        draw_list->AddText(pos, color, text);
    }

    std::vector<Member> CollectMembers()
    {
        std::vector<Member> party_members;
        const auto party = GW::PartyMgr::GetPartyInfo();
        const auto self_id = GW::Agents::GetControlledCharacterId();
        const auto self = static_cast<GW::AgentLiving*>(GW::Agents::GetAgentByID(self_id));
        if (!party || !self || !self->GetIsLivingType()) {
            return party_members;
        }
        const auto add = [&party_members, self_id](const uint32_t agent_id, const uint32_t hero_id = 0, const bool own_hero = false) {
            if (agent_id != 0) {
                Member member;
                member.agent_id = agent_id;
                member.is_self = agent_id == self_id;
                member.hero_id = hero_id;
                member.own_hero = own_hero;
                party_members.push_back(member);
            }
        };

        // Your character and heroes first, then the other players with their heroes, then henchmen
        add(self_id);
        for (const auto& hero : party->heroes) {
            if (hero.owner_player_id == self->login_number) {
                add(hero.agent_id, static_cast<uint32_t>(hero.hero_id), true);
            }
        }
        for (const auto& player : party->players) {
            if (player.login_number == self->login_number) {
                continue;
            }
            if (const auto other = GW::PlayerMgr::GetPlayerByID(player.login_number)) {
                add(other->agent_id);
            }
            for (const auto& hero : party->heroes) {
                if (hero.owner_player_id == player.login_number) {
                    add(hero.agent_id, static_cast<uint32_t>(hero.hero_id));
                }
            }
        }
        for (const auto& henchman : party->henchmen) {
            add(henchman.agent_id);
        }

        const std::array group_enabled = {settings.show_group_1, settings.show_group_2, settings.show_group_3};
        std::vector<Member> members;
        for (size_t i = 0; i < party_members.size(); i++) {
            const auto group = i / 4;
            if (group < group_enabled.size() && group_enabled[group]) {
                party_members[i].group = static_cast<int>(group);
                members.push_back(party_members[i]);
            }
        }

        if (settings.show_pets) {
            if (const auto world = GW::GetWorldContext()) {
                const auto own_id = GW::Agents::GetControlledCharacterId();
                for (const auto& pet : world->pets) {
                    if (pet.agent_id == 0 || !GW::Agents::GetAgentByID(pet.agent_id)) {
                        continue;
                    }
                    if (pet.owner_agent_id == own_id && PetBar::ReplacesUnitFrame()) {
                        continue; // the pet bar has it
                    }
                    static std::set<uint32_t> reported_pets;
                    if (reported_pets.insert(pet.agent_id).second) {
                        Log::Log("[frames] pet agent %u owner %u model files %u/%u custom name '%s'", pet.agent_id, pet.owner_agent_id, pet.model_file_id1, pet.model_file_id2,
                                 pet.pet_name ? Text::Utf8(pet.pet_name).c_str() : "");
                    }
                    Member member;
                    member.agent_id = pet.agent_id;
                    member.is_pet = true;
                    member.group = PET_GROUP;
                    members.push_back(member);
                }
            }
        }

        // Allied spirits, minions and NPC allies: one more group of four, after the pets.
        if (settings.show_allies) {
            std::set<uint32_t> shown;
            for (const auto& member : members) {
                shown.insert(member.agent_id);
            }
            if (const auto world = GW::GetWorldContext()) {
                for (const auto& pet : world->pets) {
                    shown.insert(pet.agent_id);
                }
            }
            int added = 0;
            for (const auto agent_id : party->others) {
                if (agent_id == 0 || added >= 4 || shown.contains(agent_id)) {
                    continue;
                }
                const auto living = static_cast<GW::AgentLiving*>(GW::Agents::GetAgentByID(agent_id));
                if (!living || !living->GetIsLivingType() || !living->GetIsAlive() || living->allegiance == GW::Constants::Allegiance::Enemy) {
                    continue;
                }
                Member member;
                member.agent_id = agent_id;
                member.is_ally = true;
                member.group = ALLY_GROUP;
                members.push_back(member);
                shown.insert(agent_id);
                added++;
            }
        }
        return members;
    }

    std::string NameOf(const GW::AgentLiving* living)
    {
        if (living->login_number != 0) {
            const auto player = GW::PlayerMgr::GetPlayerByID(living->login_number);
            return player ? EncodedName(player->name_enc) : std::string();
        }
        return EncodedName(GW::Agents::GetAgentEncName(living->agent_id));
    }

    // The minions a necromancer or ritualist controls are the one thing that stacks
    void AddMinions(Auras& auras, const uint32_t agent_id)
    {
        const auto world = GW::GetWorldContext();
        if (!settings.show_boons || !world) {
            return;
        }
        // the first entry is the one that counts; the list can hold the same owner more than once
        for (const auto& minions : world->controlled_minion_count) {
            if (minions.agent_id == agent_id) {
                if (minions.minion_count > 0) {
                    auras.lasting.push_back({EffectIcon::MinionSkill, EffectIcon::Kind::Boon, 0.f, -1, static_cast<int>(minions.minion_count)});
                }
                break;
            }
        }
    }

    void AddMorale(Auras& auras, const uint32_t agent_id)
    {
        const int change = Party::MoraleOf(agent_id) - 100;
        if (change > 0 && settings.show_boons) {
            auras.lasting.push_back({GW::Constants::SkillID::No_Skill, EffectIcon::Kind::Boon, 0.f, -1, 0, change});
        }
        else if (change < 0) {
            auras.harms.push_back({GW::Constants::SkillID::No_Skill, EffectIcon::Kind::Condition, 0.f, -1, 0, change});
        }
    }

    Auras CollectAuras(const uint32_t agent_id)
    {
        Auras auras;
        std::vector<Aura> hexes;
        const auto effects = GW::Effects::GetAgentEffects(agent_id);
        if (!effects) {
            AddMinions(auras, agent_id);
            AddMorale(auras, agent_id);
            return auras;
        }
        for (const auto& effect : *effects) {
            const auto skill = GW::SkillbarMgr::GetSkillConstantData(effect.skill_id);
            if (!skill || effect.skill_id == GW::Constants::SkillID::No_Skill) {
                continue;
            }
            const float remaining = effect.duration > 0.f ? static_cast<float>(effect.GetTimeRemaining()) / 1000.f : 0.f;
            const auto rank = static_cast<int>(effect.attribute_level);
            if (skill->type == GW::Constants::SkillType::Condition) {
                auras.harms.push_back({effect.skill_id, EffectIcon::Kind::Condition, remaining, rank});
            }
            else if (skill->type == GW::Constants::SkillType::Hex) {
                hexes.push_back({effect.skill_id, EffectIcon::Kind::Hex, remaining, rank});
            }
            else if (settings.show_boons) {
                const bool temporary = effect.duration > 0.f && effect.duration < EffectIcon::BRIEF_SECONDS;
                (temporary ? auras.temporary : auras.lasting).push_back({effect.skill_id, EffectIcon::KindOf(skill), remaining, rank});
            }
        }
        auras.harms.insert(auras.harms.end(), hexes.begin(), hexes.end());
        AddMinions(auras, agent_id);
        AddMorale(auras, agent_id);
        return auras;
    }

    void AuraTooltip(const Aura& aura)
    {
        if (aura.change) {
            GwTooltip::Tip(EffectIcon::MoraleWords(aura.change), aura.change);
            return;
        }
        if (aura.count > 0) {
            GwTooltip::Tip("Controlling %d minion%s", aura.count, aura.count == 1 ? "" : "s");
            return;
        }
        SkillTooltip::Show(aura.skill_id, aura.rank, aura.remaining > 0.5f ? aura.remaining : 0.f);
    }

    constexpr float FLASH_THRESHOLD = 3.f;

    // Buffs and conditions that are about to run out fade out and back in, like in Guild Wars 2
    ImU32 AuraTint(const Aura& aura)
    {
        if (!settings.debuff_timers || aura.remaining <= 0.f || aura.remaining >= FLASH_THRESHOLD) {
            return IM_COL32_WHITE;
        }
        const auto wave = 0.5f + 0.5f * std::cos(static_cast<float>(ImGui::GetTime()) * 5.5f);
        return IM_COL32(255, 255, 255, static_cast<int>(70.f + 185.f * wave));
    }

    void DrawAuraIcon(ImDrawList* draw_list, const ImVec2& min, const float cell, const Aura& aura, const bool lasting)
    {
        EffectIcon::Draw(draw_list, {aura.skill_id, aura.kind, aura.remaining, 0.f, aura.count, aura.change ? EffectIcon::MoralePicture(aura.change) : nullptr, aura.change, lasting}, min,
                         {min.x + cell, min.y + cell}, false, AuraTint(aura));
    }

    // How many icons wide the three rows are, which is how much room the frame has to leave
    size_t AuraColumns(const Auras& auras)
    {
        return std::min(MAX_PER_ROW, std::max({auras.temporary.size(), auras.lasting.size(), auras.harms.size()}));
    }

    float AuraHeight(const Auras& auras, const float cell)
    {
        const int rows = !auras.harms.empty() ? 3 : !auras.lasting.empty() ? 2 : !auras.temporary.empty() ? 1 : 0;
        return static_cast<float>(rows) * cell;
    }

    void DrawAuraRows(ImDrawList* draw_list, const ImVec2& origin, const Auras& auras, const float cell)
    {
        const auto mouse = ImGui::GetMousePos();
        const std::vector<Aura>* rows[3] = {&auras.temporary, &auras.lasting, &auras.harms};
        for (size_t row = 0; row < 3; row++) {
            for (size_t column = 0; column < rows[row]->size() && column < MAX_PER_ROW; column++) {
                const auto& aura = (*rows[row])[column];
                // square cells that touch, as Guild Wars 2's
                const ImVec2 min{origin.x + static_cast<float>(column) * cell, origin.y + static_cast<float>(row) * cell};
                DrawAuraIcon(draw_list, min, cell, aura, row == 1);
                if (mouse.x >= min.x && mouse.x < min.x + cell && mouse.y >= min.y && mouse.y < min.y + cell) {
                    AuraTooltip(aura);
                }
            }
        }
    }

    struct FrameView {
        ImDrawList* draw_list;
        const GW::AgentLiving* agent;
        ImVec2 origin;
        ImVec2 max;
        float width;
        float height;
        float scale;
        float shown_health;
        bool dead;
        bool is_self;
        bool highlighted;
        GW::Constants::Profession primary;
        GW::Constants::Profession secondary;
    };

    std::string HealthText(const FrameView& view)
    {
        char text[40] = {};
        const auto max_hp = GameData::MaxHp(view.agent);
        const auto percent = std::round(view.agent->hp * 100.f);
        char current[16] = {};
        if (max_hp > 0) {
            GameData::FormatValue(current, sizeof(current), view.agent->hp * static_cast<float>(max_hp));
        }
        if (view.dead) {
            snprintf(text, sizeof(text), settings.style == 1 ? "Defeated" : "Dead");
        }
        else if (settings.health_text == 1 || (settings.health_text > 1 && max_hp == 0) || (settings.style == 1 && settings.health_text == 3)) {
            snprintf(text, sizeof(text), "%.0f%%", percent);
        }
        else if (settings.health_text == 2) {
            snprintf(text, sizeof(text), "%s", current);
        }
        else if (settings.health_text == 3) {
            snprintf(text, sizeof(text), "%s | %.0f%%", current, percent);
        }
        return text;
    }

    // Guild Wars 2 health colors: green while healthy, a warm orange around the middle, red when low
    ImU32 HealthByAmount(const float health)
    {
        constexpr ImU32 healthy = IM_COL32(61, 139, 55, 255);
        constexpr ImU32 hurt = IM_COL32(226, 150, 44, 255);
        constexpr ImU32 critical = IM_COL32(204, 52, 42, 255);
        const auto fraction = std::clamp(health, 0.f, 1.f);
        if (fraction >= 0.6f) {
            return healthy;
        }
        if (fraction >= 0.4f) {
            return GwUi::Lerp(hurt, healthy, (fraction - 0.4f) / 0.2f);
        }
        if (fraction >= 0.25f) {
            return hurt;
        }
        if (fraction >= 0.1f) {
            return GwUi::Lerp(critical, hurt, (fraction - 0.1f) / 0.15f);
        }
        return critical;
    }

    // The grainy brush-stroke fill of the target frame's health bar, in the bar's own colour. The picture is a little
    // darker than white, so the colour is lifted to match.
    void PaintFill(ImDrawList* draw_list, const ImVec2& min, const ImVec2& max, const ImU32 color, const float fraction, const float fallback_top, const float fallback_bottom)
    {
        static IDirect3DTexture9** fill = nullptr;
        if (!fill) {
            fill = Textures::FromAsset("gw2/target/fill.png");
        }
        if (fill && *fill) {
            draw_list->AddImage(*fill, min, max, {0.f, 0.f}, {std::clamp(fraction, 0.f, 1.f), 1.f}, Scale(color, 1.2f));
            return;
        }
        draw_list->AddRectFilledMultiColor(min, max, Scale(color, fallback_top), Scale(color, fallback_top), Scale(color, fallback_bottom), Scale(color, fallback_bottom));
    }

    ImU32 BarColor(const FrameView& view)
    {
        if (settings.style == 1 && settings.dynamic_health_color) {
            const auto dynamic = HealthByAmount(view.shown_health) | IM_COL32_A_MASK;
            return view.dead ? Grey(dynamic) : dynamic;
        }
        auto color = settings.class_colors ? ProfessionColor(view.primary) : settings.health_color.value;
        if (!settings.class_colors && settings.health_color.value == 0) {
            color = HealthGradient(view.shown_health);
        }
        color |= IM_COL32_A_MASK;
        return view.dead ? Grey(color) : color;
    }

    void PaintClassic(const FrameView& view)
    {
        const auto draw_list = view.draw_list;
        const auto scale = view.scale;
        const auto& origin = view.origin;
        const auto& max = view.max;
        const auto inner = 2.f * scale;
        draw_list->AddRectFilled(origin, max, settings.background_color);

        auto bar_left = origin.x + inner;
        if (settings.show_profession_icons) {
            const auto icon = (view.height - 3.f * inner) / 2.f;
            const GW::Constants::Profession professions[] = {view.primary, view.secondary};
            for (size_t i = 0; i < 2; i++) {
                if (professions[i] == GW::Constants::Profession::None) {
                    continue;
                }
                const auto texture = GameData::ProfessionIcon(professions[i]);
                if (texture && *texture) {
                    const ImVec2 min{origin.x + inner, origin.y + inner + static_cast<float>(i) * (icon + inner)};
                    const auto uv1 = GwUi::UvCrop(*texture, {icon, icon});
                    draw_list->AddImage(*texture, min, {min.x + icon, min.y + icon}, {0.f, 0.f}, uv1, view.dead ? IM_COL32(150, 150, 150, 200) : IM_COL32_WHITE);
                }
            }
            bar_left += icon + inner;
        }

        const bool show_energy = settings.show_energy && view.is_self;
        const auto energy_height = show_energy ? settings.energy_height * scale : 0.f;
        const auto bar_right = max.x - inner;
        const auto bar_top = origin.y + inner;
        const auto bar_bottom = max.y - inner - (show_energy ? energy_height + inner : 0.f);

        draw_list->AddRectFilled({bar_left, bar_top}, {bar_right, bar_bottom}, IM_COL32(8, 9, 11, 255));
        const auto fill_color = BarColor(view);
        const auto fill_right = bar_left + (bar_right - bar_left) * std::clamp(view.shown_health, 0.f, 1.f);
        if (fill_right > bar_left) {
            PaintFill(draw_list, {bar_left, bar_top}, {fill_right, bar_bottom}, fill_color, view.shown_health, 1.15f, 0.72f);
        }
        if (show_energy) {
            const ImVec2 energy_min{bar_left, bar_bottom + inner};
            const ImVec2 energy_max{bar_right, bar_bottom + inner + energy_height};
            draw_list->AddRectFilled(energy_min, energy_max, IM_COL32(8, 9, 11, 255));
            draw_list->AddRectFilled(energy_min, {energy_min.x + (energy_max.x - energy_min.x) * std::clamp(view.agent->energy, 0.f, 1.f), energy_max.y}, settings.energy_color);
        }

        const auto font = ImGui::GetFont();
        const auto font_size = ImGui::GetFontSize() * settings.text_scale;
        const auto name_size = font_size * TextSizes::unitName;
        const auto health_size = font_size * TextSizes::unitHealth;
        const auto name_y = bar_top + (bar_bottom - bar_top - name_size) / 2.f;
        const auto text_y = bar_top + (bar_bottom - bar_top - health_size) / 2.f;
        const auto health_text = HealthText(view);
        const auto text_width = font->CalcTextSizeA(health_size, FLT_MAX, 0.f, health_text.c_str()).x;
        const auto text_left = bar_right - text_width - 4.f * scale;
        const auto name_left = bar_left + 4.f * scale;
        const auto name = NameOf(view.agent);
        draw_list->PushClipRect({bar_left, bar_top}, {bar_right, bar_bottom}, true);
        draw_list->PushClipRect({name_left, bar_top}, {std::max(name_left, text_left - 4.f * scale), bar_bottom}, true);
        draw_list->AddText(font, name_size, {name_left + 1.f, name_y + 1.f}, IM_COL32(0, 0, 0, 230), name.c_str());
        draw_list->AddText(font, name_size, {name_left, name_y}, view.dead ? IM_COL32(170, 170, 170, 255) : IM_COL32_WHITE, name.c_str());
        draw_list->PopClipRect();
        draw_list->AddText(font, health_size, {text_left + 1.f, text_y + 1.f}, IM_COL32(0, 0, 0, 230), health_text.c_str());
        draw_list->AddText(font, health_size, {text_left, text_y}, IM_COL32_WHITE, health_text.c_str());
        draw_list->PopClipRect();

        draw_list->AddRect(origin, max, view.highlighted ? settings.target_color.value : settings.border_color.value, 0.f, 0, view.highlighted ? 2.f : 1.f);
    }

    void HandleInteraction(const uint32_t agent_id)
    {
        if (ImGui::IsItemActivated()) {
            dragged = false;
        }
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, DRAG_THRESHOLD)) {
            dragged = true;
            if (!UnitFrames::Instance().lock_move) {
                const auto window_pos = ImGui::GetWindowPos();
                const auto delta = ImGui::GetIO().MouseDelta;
                ImGui::SetWindowPos({window_pos.x + delta.x, window_pos.y + delta.y});
            }
        }
        if (ImGui::IsItemDeactivated() && !dragged && ImGui::IsItemHovered()) {
            GW::GameThread::Enqueue([agent_id] { GW::Agents::ChangeTarget(agent_id); });
        }
    }

    void Outlined(ImDrawList* draw_list, ImFont* font, const float size, const ImVec2& pos, const ImU32 color, const char* text)
    {
        constexpr ImU32 outline = IM_COL32(0, 0, 0, 235);
        for (const auto& offset : {ImVec2(-1.f, 0.f), ImVec2(1.f, 0.f), ImVec2(0.f, -1.f), ImVec2(0.f, 1.f)}) {
            draw_list->AddText(font, size, {pos.x + offset.x, pos.y + offset.y}, outline, text);
        }
        draw_list->AddText(font, size, pos, color, text);
    }

    void ProfessionIcon(ImDrawList* draw_list, const GW::Constants::Profession profession, const ImVec2& min, const float size, const ImU32 tint)
    {
        if (profession == GW::Constants::Profession::None) {
            // Pets have no profession: a paw print instead
            const auto glyph_size = size * 0.85f;
            const auto extent = ImGui::GetFont()->CalcTextSizeA(glyph_size, FLT_MAX, 0.f, ICON_FA_PAW);
            draw_list->AddText(ImGui::GetFont(), glyph_size, {min.x + (size - extent.x) / 2.f, min.y + (size - extent.y) / 2.f}, tint, ICON_FA_PAW);
            return;
        }
        const auto texture = Textures::FromAsset(std::format("gw1/professions/{:02}.png", static_cast<uint32_t>(profession)), Textures::Variant::WhiteMask);
        if (texture && *texture) {
            const auto uv1 = GwUi::UvCrop(*texture, {size, size});
            draw_list->AddImage(*texture, min, {min.x + size, min.y + size}, {0.f, 0.f}, uv1, tint);
        }
    }

    // Portraits are PNG cut-outs in the assets folder: assets/gw1/hero_portraits/NN.png (NN = hero id) and
    // assets/gw1/profession_portraits/NN.png for everyone else (your own character, mercenaries). The cloud textures for the
    // tile background are GW Companion's own art, in assets/ui. Without the files the tile falls back to the class emblem.
    constexpr const char* cloud_pattern_names[] = {"Soft clouds", "Fine mist", "Large patches"};
    constexpr const char* cloud_files[] = {"ui/frame_cloud.png", "ui/frame_cloud_fine.png", "ui/frame_cloud_patches.png"};

    bool HasHeroPortrait(const uint32_t hero_id)
    {
        return (hero_id >= 1 && hero_id <= 27) || (hero_id >= 36 && hero_id <= 39);
    }

    // Pet portraits (assets/gw1/pet_portraits/NN.png, NN = the number below minus 300), matched on the pet's species name
    constexpr std::array<std::pair<std::string_view, uint32_t>, 37> pet_portraits = {{
        {"Albino Rat", 301},
        {"Black Bear", 302},
        {"Black Moa", 303},
        {"Black Wolf", 304},
        {"Crocodile", 305},
        {"Hyena", 306},
        {"Iguana", 307},
        {"Jahai Rat", 308},
        {"Jingle Bear", 309},
        {"Lion", 310},
        {"Lioness", 311},
        {"Lurker", 312},
        {"Lynx", 313},
        {"Melandru's Stalker", 314},
        {"Moss Spider", 315},
        {"Panda", 316},
        {"Polar Bear", 317},
        {"Racing Beetle", 318},
        {"Reef Lurker", 319},
        {"Tiger", 320},
        {"Warthog", 321},
        {"White Tiger", 322},
        {"White Wolf", 323},
        {"Wolf", 324},
        {"Black Widow", 325},
        {"Crane", 326},
        {"Dune Lizard", 327},
        {"Flamingo", 328},
        {"Moa Bird", 329},
        {"Mountain Eagle", 330},
        {"Phoenix", 331},
        {"Rainbow Phoenix", 332},
        {"Raven", 333},
        {"White Crab", 334},
        {"White Moa", 335},
        {"White Jingle Moa", 336},
        {"Hound of Balthazar", 337}
    }};

    // Pets are named like "Pet - Dire Flamingo": take the longest species name the agent name ends with
    uint32_t PetPortraitResource(const std::string& agent_name)
    {
        std::string lower = agent_name;
        std::ranges::transform(lower, lower.begin(), [](const char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
        uint32_t best_resource = 0;
        size_t best_length = 0;
        for (const auto& [name, resource] : pet_portraits) {
            std::string species(name);
            std::ranges::transform(species, species.begin(), [](const char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
            if (species.size() <= best_length || species.size() > lower.size() || !lower.ends_with(species)) {
                continue;
            }
            const auto start = lower.size() - species.size();
            if (start == 0 || lower[start - 1] == ' ') {
                best_resource = resource;
                best_length = species.size();
            }
        }
        return best_resource;
    }

    IDirect3DTexture9** PortraitTexture(const Member& member, const GW::Constants::Profession primary, const std::string& pet_name, const float height)
    {
        const auto variant = height <= 106.f ? Textures::Variant::Portrait96 : height <= 210.f ? Textures::Variant::Portrait192 : Textures::Variant::Original;
        if (member.is_pet) {
            const auto resource = PetPortraitResource(pet_name);
            static std::set<std::string> reported;
            if (reported.insert(pet_name).second) {
                Log::Log("[frames] pet agent name '%s' -> portrait %u", pet_name.c_str(), resource);
            }
            return resource ? Textures::FromAsset(std::format("gw1/pet_portraits/{:02}.png", resource - 300), variant) : nullptr;
        }
        if (HasHeroPortrait(member.hero_id)) {
            return Textures::FromAsset(std::format("gw1/hero_portraits/{:02}.png", member.hero_id), variant);
        }
        const auto profession = static_cast<uint32_t>(primary);
        return profession >= 1 && profession <= 10 ? Textures::FromAsset(std::format("gw1/profession_portraits/{:02}.png", profession), variant) : nullptr;
    }

    IDirect3DTexture9** CloudTexture()
    {
        return Textures::FromAsset(cloud_files[std::clamp(settings.cloud_pattern, 0, 2)]);
    }

    // Top-aligned crop so the head stays in frame when the render is taller than the tile
    void PortraitUv(IDirect3DTexture9* texture, const float aspect, ImVec2& uv0, ImVec2& uv1)
    {
        uv0 = {0.f, 0.f};
        uv1 = {1.f, 1.f};
        D3DSURFACE_DESC desc{};
        if (!texture || FAILED(texture->GetLevelDesc(0, &desc)) || desc.Width == 0 || desc.Height == 0) {
            return;
        }
        const auto image_aspect = static_cast<float>(desc.Width) / static_cast<float>(desc.Height);
        if (image_aspect > aspect) {
            const auto visible = aspect / image_aspect;
            uv0.x = (1.f - visible) / 2.f;
            uv1.x = uv0.x + visible;
        }
        else {
            uv1.y = image_aspect / aspect;
        }
    }

    bool HeroSkillToggle(const Member& member, const ImVec2& origin, const float width, const float height)
    {
        bool expanded = expanded_hero_bars.contains(member.hero_id);
        if (ImGui::InvisibleButton("##hero_profession", {width, height})) {
            if (expanded) {
                expanded_hero_bars.erase(member.hero_id);
            }
            else {
                expanded_hero_bars.insert(member.hero_id);
            }
            expanded = !expanded;
        }
        if (ImGui::IsItemHovered()) {
            GwTooltip::Tip("%s", expanded ? "Hide hero skills" : "Show hero skills");
        }
        ImGui::SetCursorScreenPos({origin.x + width, origin.y});
        return expanded;
    }

    void UseHeroSkill(const uint32_t agent_id, const size_t slot, const GW::Constants::SkillID skill_id)
    {
        GW::GameThread::Enqueue([agent_id, slot, skill_id] {
            if (GW::Map::GetInstanceType() != GW::Constants::InstanceType::Explorable || GW::Map::GetIsInCinematic()) {
                return;
            }
            const auto bar = GW::SkillbarMgr::GetSkillbar(agent_id);
            const auto party = GW::PartyMgr::GetPartyInfo();
            const auto owner = GW::PlayerMgr::GetPlayerNumber();
            if (!party || !owner || !bar || bar->agent_id != agent_id || bar->skills[slot].skill_id != skill_id || bar->skills[slot].GetRecharge()) {
                return;
            }
            constexpr GW::UI::ControlAction first_skill[] = {
                GW::UI::ControlAction_Hero1Skill1, GW::UI::ControlAction_Hero2Skill1,
                GW::UI::ControlAction_Hero3Skill1, GW::UI::ControlAction_Hero4Skill1,
                GW::UI::ControlAction_Hero5Skill1, GW::UI::ControlAction_Hero6Skill1,
                GW::UI::ControlAction_Hero7Skill1,
            };
            size_t index = 0;
            for (const auto& hero : party->heroes) {
                if (hero.owner_player_id != owner) {
                    continue;
                }
                if (hero.agent_id == agent_id && index < std::size(first_skill)) {
                    GW::UI::Keypress(static_cast<GW::UI::ControlAction>(first_skill[index] + slot));
                    return;
                }
                ++index;
            }
        });
    }

    void DrawHeroSkills(const Member& member, const float scale, const float inset, const bool dead)
    {
        const auto bar = GW::SkillbarMgr::GetSkillbar(member.agent_id);
        if (!bar || bar->agent_id != member.agent_id) {
            return;
        }

        const auto draw_list = ImGui::GetWindowDrawList();
        const float side = std::round(22.f * scale);
        const bool can_use = !dead && GW::Map::GetInstanceType() == GW::Constants::InstanceType::Explorable;
        ImGui::Indent(inset);
        for (size_t slot = 0; slot < std::size(bar->skills); ++slot) {
            if (slot) {
                ImGui::SameLine(0.f, 2.f * scale);
            }
            const auto& skill = bar->skills[slot];
            const bool filled = skill.skill_id != GW::Constants::SkillID::No_Skill;
            const bool disabled = filled && (bar->disabled & (1u << slot)) != 0;
            const auto recharge = filled ? skill.GetRecharge() : 0u;
            const auto at = ImGui::GetCursorScreenPos();
            const ImVec2 end{at.x + side, at.y + side};
            ImGui::PushID(static_cast<int>(slot));
            const bool clicked = ImGui::InvisibleButton("##hero_skill", {side, side});
            const bool hovered = filled && ImGui::IsItemHovered();
            ImGui::PopID();

            draw_list->AddRectFilled(at, end, IM_COL32(12, 12, 14, 240));
            if (filled) {
                const auto icon = GameData::SkillIcon(skill.skill_id);
                if (icon && *icon) {
                    draw_list->AddImage(*icon, {at.x + 1.f, at.y + 1.f}, {end.x - 1.f, end.y - 1.f},
                                        {0.f, 0.f}, {1.f, 1.f}, dead || recharge ? IM_COL32(140, 140, 140, 255) : IM_COL32_WHITE);
                }
                // Shift-click disables automatic use only. Keep the skill clickable
                // and draw the cooldown above the slash so it stays legible.
                if (disabled) {
                    draw_list->AddRectFilled(at, end, IM_COL32(10, 5, 5, 72));
                    const float pad = std::max(2.f, side * .12f);
                    const ImVec2 from{at.x + pad, end.y - pad}, to{end.x - pad, at.y + pad};
                    draw_list->AddLine(from, to, IM_COL32(30, 5, 3, 240), std::max(3.f, side * .18f));
                    draw_list->AddLine(from, to, IM_COL32(255, 78, 60, 255), std::max(1.5f, side * .095f));
                }
                if (recharge) {
                    const auto seconds = std::to_string((recharge + 999u) / 1000u);
                    const auto font = Fonts::Quest();
                    const float size = TextSizes::cooldown * 0.65f * scale;
                    const auto extent = font->CalcTextSizeA(size, FLT_MAX, 0.f, seconds.c_str());
                    Outlined(draw_list, font, size, {at.x + (side - extent.x) / 2.f, at.y + (side - extent.y) / 2.f}, IM_COL32_WHITE, seconds.c_str());
                }
            }
            const auto border = disabled ? IM_COL32(181, 62, 45, 255) : IM_COL32(82, 72, 53, 235);
            draw_list->AddRect(at, end, hovered ? IM_COL32(225, 198, 129, 255) : border);
            if (hovered) {
                SkillTooltip::Show(skill.skill_id, -1, static_cast<float>(recharge) / 1000.f);
            }
            if (clicked && filled && can_use && !recharge) {
                UseHeroSkill(member.agent_id, slot, skill.skill_id);
            }
        }
        ImGui::Unindent(inset);
    }

    // A soft light behind the face. One shared alpha mask, tinted for each profession.
    IDirect3DTexture9* PortraitLight()
    {
        static const auto light = [] {
            constexpr int side = 64;
            std::vector<uint32_t> pixels(side * side);
            for (int y = 0; y < side; ++y) {
                for (int x = 0; x < side; ++x) {
                    const float dx = (static_cast<float>(x) - 31.5f) / 42.f;
                    const float dy = (static_cast<float>(y) - 21.f) / 35.f;
                    const float falloff = std::max(0.f, 1.f - dx * dx - dy * dy);
                    pixels[y * side + x] = 0x00ffffffu | (static_cast<uint32_t>(falloff * falloff * 255.f) << 24);
                }
            }
            const auto slot = Textures::NewSlot();
            Textures::QueueArgb(slot, std::move(pixels), side, side);
            return slot;
        }();
        return *light;
    }

    float PortraitZoom(const uint32_t hero)
    {
        using enum GW::Constants::HeroID;
        switch (hero) {
            case Livia:
            case Zenmai:
            case MasterOfWhispers: return 1.16f;
            case Melonni:
            case Tahlkora:
            case Koss:
            case PyreFierceshot:
            case GeneralMorgahn: return 1.09f;
            case Vekk: return 0.88f;
            case MOX:
            case Ogden: return 0.95f;
            default: return 1.f;
        }
    }

    void DrawGuildWars2Frame(const Member& member, const int index, const float scale)
    {
        const auto agent = static_cast<GW::AgentLiving*>(GW::Agents::GetAgentByID(member.agent_id));
        if (!agent || !agent->GetIsLivingType()) {
            return;
        }
        const auto height = std::round(settings.portrait_size * scale);
        const auto portrait_width = std::round(height * 0.9f);
        const auto column_width = std::round(16.f * scale);
        const auto origin = ImGui::GetCursorScreenPos();
        const ImVec2 portrait_min{origin.x + column_width, origin.y};
        const ImVec2 portrait_max{portrait_min.x + portrait_width, origin.y + height};

        ImGui::PushID(index);
        const bool can_expand = member.own_hero && static_cast<GW::Constants::Profession>(agent->primary) != GW::Constants::Profession::None;
        const bool expanded = can_expand && HeroSkillToggle(member, origin, column_width, std::min(height, 18.f * scale));
        ImGui::InvisibleButton("##frame", {can_expand ? portrait_width : column_width + portrait_width, height});
        const bool hovered = ImGui::IsItemHovered();
        HandleInteraction(member.agent_id);
        const float aura_margin = std::round(2.f * scale);
        const float cell = std::round((settings.aura_size + ICON_GAP) * scale);
        ImGui::SameLine(0.f, aura_margin);
        const auto auras = settings.show_debuffs ? CollectAuras(member.agent_id) : Auras{};
        const auto row_height = std::max(height, AuraHeight(auras, cell));
        ImGui::Dummy({static_cast<float>(AuraColumns(auras)) * cell, row_height});

        auto& shown = displayed_health.try_emplace(member.agent_id, agent->hp).first->second;
        const bool dead = agent->GetIsDead() || agent->hp <= 0.f;
        const auto target_health = dead ? 0.f : std::clamp(agent->hp, 0.f, 1.f);
        shown = settings.smooth_health ? shown + (target_health - shown) * std::min(1.f, ImGui::GetIO().DeltaTime * 12.f) : target_health;
        const bool targeted = settings.highlight_target && GW::Agents::GetTargetId() == member.agent_id;
        const auto primary = member.is_pet ? GW::Constants::Profession::None : static_cast<GW::Constants::Profession>(agent->primary);
        const auto secondary = member.is_pet ? GW::Constants::Profession::None : static_cast<GW::Constants::Profession>(agent->secondary);
        const FrameView view{ImGui::GetWindowDrawList(), agent, origin, portrait_max, portrait_width, height, scale, shown, dead, member.is_self, targeted, primary, secondary};
        const auto draw_list = view.draw_list;

        const auto backdrop = ProfessionColor(primary);
        const auto with_alpha = [](const ImU32 color, const float alpha) { return (color & 0x00FFFFFF) | (static_cast<ImU32>(std::clamp(alpha, 0.f, 1.f) * 255.f) << 24); };
        const ImU32 tile = settings.tint_by_profession ? GwUi::Lerp(backdrop, IM_COL32(97, 104, 110, 255), 0.42f) : static_cast<ImU32>(settings.tile_color.value);
        const auto top_color = with_alpha(Scale(tile, settings.tile_brightness), settings.tile_opacity);
        const auto bottom_color = with_alpha(Scale(tile, settings.tile_brightness * 0.38f), settings.tile_opacity);
        draw_list->AddRectFilledMultiColor(portrait_min, portrait_max, top_color, top_color, bottom_color, bottom_color);
        if (const auto light = PortraitLight()) {
            const auto glow = Scale(GwUi::Lerp(tile, IM_COL32_WHITE, 0.24f), settings.tile_brightness * 1.9f);
            draw_list->AddImage(light, portrait_min, portrait_max, {0.f, 0.f}, {1.f, 1.f}, with_alpha(glow, settings.tile_opacity * 0.75f));
        }
        if (const auto cloud = CloudTexture(); cloud && *cloud) {
            const auto span = 1.f / std::max(settings.cloud_zoom, 1.f);
            ImVec2 uv0{settings.cloud_offset_x * (1.f - span), settings.cloud_offset_y * (1.f - span)};
            ImVec2 uv1{uv0.x + span, uv0.y + span};
            if (settings.cloud_alternate && (index & 1) != 0) {
                std::swap(uv0, uv1);
            }
            draw_list->AddImage(*cloud, portrait_min, portrait_max, uv0, uv1, with_alpha(Scale(tile, settings.cloud_brightness), settings.cloud_opacity));
        }
        const auto portrait = PortraitTexture(member, primary, member.is_pet ? NameOf(agent) : std::string(), height);
        if (portrait && *portrait) {
            ImVec2 uv0;
            ImVec2 uv1;
            PortraitUv(*portrait, portrait_width / height, uv0, uv1);
            const float zoom = PortraitZoom(member.hero_id);
            const float inset = std::round(portrait_width * (1.f - zoom) * 0.5f);
            const float top = std::round(height * (1.f - zoom) * (zoom > 1.f ? 0.36f : 0.48f));
            const ImVec2 start{portrait_min.x + inset, portrait_min.y + top};
            const ImVec2 end{portrait_max.x - inset, start.y + std::round(height * zoom)};
            draw_list->PushClipRect(portrait_min, portrait_max, true);
            draw_list->AddImage(*portrait, start, end, uv0, uv1, dead ? IM_COL32(150, 150, 150, 255) : IM_COL32_WHITE);
            draw_list->PopClipRect();
        }
        else {
            const auto emblem_size = std::min(portrait_width, height) * 0.74f;
            ProfessionIcon(draw_list, primary, {(portrait_min.x + portrait_max.x - emblem_size) / 2.f, portrait_min.y + (height - emblem_size) * 0.42f}, emblem_size, dead ? IM_COL32(120, 120, 120, 200) : IM_COL32(255, 255, 255, 240));
        }
        if (dead) {
            draw_list->AddRectFilled(portrait_min, portrait_max, IM_COL32(0, 0, 0, 110));
        }

        const auto font = ImGui::GetFont();
        const auto font_size = ImGui::GetFontSize() * settings.text_scale;
        if (settings.show_names) {
            const auto name = NameOf(agent);
            draw_list->PushClipRect(portrait_min, portrait_max, true);
            Outlined(draw_list, font, font_size * 0.85f * TextSizes::unitName, {portrait_min.x + 3.f * scale, portrait_min.y + 2.f * scale}, IM_COL32(244, 238, 224, 255), name.c_str());
            draw_list->PopClipRect();
        }

        const auto bar_height = std::round(12.f * scale);
        const ImVec2 bar_min{portrait_min.x, portrait_max.y - bar_height};
        draw_list->AddRectFilled(bar_min, portrait_max, IM_COL32(9, 14, 17, 238));
        const auto fill_color = BarColor(view);
        const auto fill_right = bar_min.x + portrait_width * std::clamp(shown, 0.f, 1.f);
        if (fill_right > bar_min.x) {
            const auto upper = Scale(fill_color, 1.08f);
            const auto lower = Scale(fill_color, 0.69f);
            draw_list->AddRectFilledMultiColor({bar_min.x, bar_min.y + 1.f}, {fill_right, portrait_max.y}, upper, upper, lower, lower);
            draw_list->AddRectFilled({bar_min.x, bar_min.y + 1.f}, {fill_right, bar_min.y + 2.f}, IM_COL32(255, 255, 218, 48));
        }
        draw_list->AddLine(bar_min, {portrait_max.x, bar_min.y}, IM_COL32(0, 0, 0, 255));

        if (settings.show_energy && member.is_self) {
            const auto energy_height = std::max(2.f, std::round(settings.energy_height * 0.6f * scale));
            const ImVec2 energy_min{portrait_min.x, bar_min.y - energy_height};
            draw_list->AddRectFilled(energy_min, {portrait_max.x, bar_min.y}, IM_COL32(8, 10, 18, 215));
            draw_list->AddRectFilled(energy_min, {portrait_min.x + portrait_width * std::clamp(agent->energy, 0.f, 1.f), bar_min.y}, settings.energy_color);
        }

        const auto health_text = HealthText(view);
        const auto text_size = font->CalcTextSizeA(font_size * 0.8f * TextSizes::unitHealth, FLT_MAX, 0.f, health_text.c_str());
        GwUi::ShadowText(draw_list, font, font_size * 0.8f * TextSizes::unitHealth, {std::round((portrait_min.x + portrait_max.x - text_size.x) / 2.f), std::round((bar_min.y + portrait_max.y - text_size.y) / 2.f)}, IM_COL32_WHITE, health_text.c_str());

        // Only the health bar is outlined; the portrait itself has no border. The Border color setting controls this outline.
        draw_list->AddRect(bar_min, portrait_max, settings.border_color.value);
        if (targeted) {
            draw_list->AddRect({portrait_min.x - 1.f, portrait_min.y - 1.f}, {portrait_max.x + 1.f, portrait_max.y + 1.f}, settings.target_color.value, 0.f, 0, 2.f);
        }

        // Join the badge to the portrait and taper the strip below the last label.
        const auto emblem = 15.f * scale;
        const auto level_size = font_size * 0.8f * TextSizes::unitLevel;
        char level[12];
        snprintf(level, sizeof(level), "%u", static_cast<unsigned>(agent->level));
        const auto level_extent = font->CalcTextSizeA(level_size, FLT_MAX, 0.f, level);
        const bool has_secondary = secondary != GW::Constants::Profession::None && settings.show_profession_icons;
        const auto secondary_size = 11.f * scale;
        const auto pad = 2.f * scale;
        const auto gap = 1.f * scale;
        const auto panel_height = pad + emblem + gap + level_extent.y + (has_secondary ? gap + secondary_size : 0.f) + pad;
        const ImVec2 panel_min{origin.x, origin.y};
        const ImVec2 panel_max{portrait_min.x, origin.y + std::min(panel_height, height)};
        constexpr auto ink = IM_COL32(7, 11, 14, 198);
        constexpr auto clear = IM_COL32(7, 11, 14, 0);
        draw_list->AddRectFilled(panel_min, panel_max, ink);
        if (panel_max.y < portrait_max.y) {
            draw_list->AddRectFilledMultiColor({origin.x, panel_max.y}, {portrait_min.x, std::min(portrait_max.y, panel_max.y + 12.f * scale)}, ink, ink, clear, clear);
        }
        const auto centre_x = (panel_min.x + panel_max.x) / 2.f;
        auto cursor_y = panel_min.y + pad;
        ProfessionIcon(draw_list, primary, {centre_x - emblem / 2.f, cursor_y}, emblem, expanded ? IM_COL32(255, 225, 153, 255) : IM_COL32_WHITE);
        cursor_y += emblem + gap;
        GwUi::ShadowText(draw_list, font, level_size, {std::round(centre_x - level_extent.x / 2.f), std::round(cursor_y)}, LEVEL_GOLD, level);
        cursor_y += level_extent.y + gap;
        if (has_secondary) {
            ProfessionIcon(draw_list, secondary, {centre_x - secondary_size / 2.f, cursor_y}, secondary_size, IM_COL32(255, 255, 255, 225));
        }

        if (hovered && !dragged) {
            const auto max_hp = GameData::MaxHp(agent);
            char points[16] = {};
            if (max_hp > 0) {
                GameData::FormatValue(points, sizeof(points), agent->hp * static_cast<float>(max_hp));
            }
            GwTooltip::Tip("%s\nLevel %u\n%s%s%.0f%%", NameOf(agent).c_str(), static_cast<unsigned>(agent->level), points, max_hp > 0 ? " | " : "", agent->hp * 100.f);
        }

        if (settings.show_debuffs) {
            DrawAuraRows(draw_list, {portrait_max.x + aura_margin, origin.y}, auras, cell);
        }
        if (expanded) {
            DrawHeroSkills(member, scale, column_width, dead);
        }
        ImGui::PopID();
    }

    void DrawFrame(const Member& member, const int index, const float scale)
    {
        const auto agent = static_cast<GW::AgentLiving*>(GW::Agents::GetAgentByID(member.agent_id));
        if (!agent || !agent->GetIsLivingType()) {
            return;
        }
        const auto width = settings.frame_width * scale;
        const auto height = settings.frame_height * scale;
        const auto origin = ImGui::GetCursorScreenPos();

        ImGui::PushID(index);
        const auto profession_column = (height - 2.f * scale) / 2.f;
        const auto primary = member.is_pet ? GW::Constants::Profession::None : static_cast<GW::Constants::Profession>(agent->primary);
        const bool can_expand = member.own_hero && settings.show_profession_icons && primary != GW::Constants::Profession::None &&
                                profession_column > 0.f && profession_column < width;
        const bool expanded = can_expand && HeroSkillToggle(member, origin, profession_column, height / 2.f);
        ImGui::InvisibleButton("##frame", {can_expand ? width - profession_column : width, height});
        HandleInteraction(member.agent_id);
        ImGui::SameLine(0.f, DEBUFF_MARGIN * scale);
        const auto auras = settings.show_debuffs ? CollectAuras(member.agent_id) : Auras{};
        const float cell = (settings.aura_size + ICON_GAP) * scale;
        const auto row_height = expanded ? std::max(height, AuraHeight(auras, cell)) : height;
        ImGui::Dummy({static_cast<float>(AuraColumns(auras)) * cell, row_height});

        auto& shown = displayed_health.try_emplace(member.agent_id, agent->hp).first->second;
        const bool dead = agent->GetIsDead() || agent->hp <= 0.f;
        const auto target_health = dead ? 0.f : std::clamp(agent->hp, 0.f, 1.f);
        shown = settings.smooth_health ? shown + (target_health - shown) * std::min(1.f, ImGui::GetIO().DeltaTime * 12.f) : target_health;

        const FrameView view{
            ImGui::GetWindowDrawList(), agent, origin, {origin.x + width, origin.y + height}, width, height, scale, shown, dead, member.is_self,
            settings.highlight_target && GW::Agents::GetTargetId() == member.agent_id, primary,
            member.is_pet ? GW::Constants::Profession::None : static_cast<GW::Constants::Profession>(agent->secondary),
        };
        PaintClassic(view);

        if (settings.show_debuffs) {
            DrawAuraRows(view.draw_list, {view.max.x + DEBUFF_MARGIN * scale, origin.y}, auras, cell);
        }
        if (expanded) {
            DrawHeroSkills(member, scale, 2.f * scale, dead);
        }
        ImGui::PopID();
    }
}

IDirect3DTexture9** UnitFrames::PetPortrait(const std::string& agent_name)
{
    const auto resource = PetPortraitResource(agent_name);
    return resource ? Textures::FromAsset(std::format("gw1/pet_portraits/{:02}.png", resource - 300)) : nullptr;
}

void UnitFrames::Init()
{
    Settings::Register("Unit Frames", &settings);
    CompanionWindow::RegisterPage("Unit Frames", ICON_FA_USERS, "Party frames in the style of Guild Wars 2", [this] { DrawPage(); }, 10.f);
}

namespace {
    const GW::UI::Frame* hidden_party = nullptr;
    const GW::UI::Frame* refused_party_hide = nullptr;

    // The Party control action can open Party Search in outposts. Change only the Party frame.
    void TendPartyWindow(const bool show_native)
    {
        if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading ||
            !GW::Map::GetIsMapLoaded()) {
            refused_party_hide = nullptr;
            return;
        }
        const auto frame = GW::UI::GetFrameByLabel(L"Party");
        if (frame != hidden_party) {
            hidden_party = nullptr;
        }
        if (frame != refused_party_hide || show_native) {
            refused_party_hide = nullptr;
        }
        if (!frame || !frame->IsCreated() || frame->IsBeingDestroyed()) {
            return;
        }
        if (show_native) {
            if (frame == hidden_party) {
                GW::UI::SetFrameVisible(frame, true);
                hidden_party = nullptr;
            }
        }
        else if (frame->IsVisible() && frame != refused_party_hide) {
            GW::UI::SetFrameVisible(frame, false);
            if (frame->IsVisible()) {
                refused_party_hide = frame;
            }
            else {
                hidden_party = frame;
            }
        }
    }
} // namespace

void UnitFrames::Update(float)
{
    if (!settings.imported_toolbox_settings) {
        settings.imported_toolbox_settings = true;
        ImportToolboxSettings();
    }
    if (!settings.portrait_background_updated) {
        settings.portrait_background_updated = true;
        // Only migrate the old cloud-only preset. Keep manually tuned tiles intact.
        if (settings.tile_brightness == 0.f && settings.tile_opacity == 0.f && settings.cloud_opacity == 0.33f &&
            settings.cloud_zoom == 1.f && settings.cloud_pattern == 1 && settings.cloud_brightness == 1.1f &&
            settings.cloud_offset_x == 0.f && settings.cloud_offset_y == 0.f && settings.cloud_alternate && settings.tint_by_profession) {
            const Options defaults;
            settings.tile_brightness = defaults.tile_brightness;
            settings.tile_opacity = defaults.tile_opacity;
            settings.cloud_opacity = defaults.cloud_opacity;
            settings.cloud_zoom = defaults.cloud_zoom;
        }
    }
    TendPartyWindow(settings.show_native_party_window);
}

void UnitFrames::Shutdown()
{
    TendPartyWindow(true);
    expanded_hero_bars.clear();
    hero_bar_character.clear();
    names.clear();
    displayed_health.clear();
}

void UnitFrames::Draw(IDirect3DDevice9*)
{
    visible = settings.visible;
    lock_move = settings.lock_move;
    if (!visible) {
        return;
    }
    const auto instance_type = GW::Map::GetInstanceType();
    if (instance_type == GW::Constants::InstanceType::Loading || (settings.hide_in_outpost && instance_type == GW::Constants::InstanceType::Outpost)) {
        return;
    }
    const auto members = CollectMembers();
    if (members.empty()) {
        return;
    }
    if (const auto character = GW::PlayerMgr::GetPlayerName(); character && hero_bar_character != character) {
        hero_bar_character = character;
        expanded_hero_bars.clear();
    }

    const auto scale = GwUi::Scale();
    ImVec2 menu_min, menu_max;
    const bool menu_open = MenuBar::PopupRect(menu_min, menu_max);
    const auto mouse = ImGui::GetMousePos();
    const bool mouse_in_menu = menu_open && mouse.x >= menu_min.x && mouse.x < menu_max.x && mouse.y >= menu_min.y && mouse.y < menu_max.y;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, 0);
    ImGui::PushStyleColor(ImGuiCol_Border, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0.f, settings.style == 1 ? std::round(settings.spacing * scale) : settings.spacing * scale});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1.f, 1.f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);

    // Every group is a window of its own so each can be dragged wherever you like
    const auto row_height = (settings.style == 1 ? settings.portrait_size : settings.frame_height) + settings.spacing;
    for (size_t first = 0; first < members.size();) {
        const auto group = members[first].group;
        size_t last = first;
        while (last < members.size() && members[last].group == group) {
            last++;
        }
        const auto ordinal = group == PET_GROUP ? 3 : group == ALLY_GROUP ? 4 : group;
        const std::string window_name = group == 0 ? std::string("Unit Frames") : group == PET_GROUP ? std::string("Unit Frames Pets") : group == ALLY_GROUP ? std::string("Unit Frames Allies") : std::format("Unit Frames {}", group + 1);
        ImGui::SetNextWindowPos({40.f, 240.f + static_cast<float>(ordinal) * (4.f * row_height + 14.f) * scale}, ImGuiCond_FirstUseEver);
        auto flags = WindowFlags(ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoFocusOnAppearing);
        if (mouse_in_menu) {
            flags |= ImGuiWindowFlags_NoMouseInputs;
        }
        if (ImGui::Begin(window_name.c_str(), nullptr, flags)) {
            const auto draw_list = ImGui::GetWindowDrawList();
            if (menu_open) {
                draw_list->AddDrawCmd();
            }
            const int first_command = draw_list->CmdBuffer.Size - 1;
            for (size_t i = first; i < last; i++) {
                if (settings.style == 1) {
                    DrawGuildWars2Frame(members[i], static_cast<int>(i), scale);
                }
                else {
                    DrawFrame(members[i], static_cast<int>(i), scale);
                }
            }
            if (menu_open) {
                GameTooltip::CutOut(draw_list, first_command, menu_min, menu_max);
            }
        }
        ImGui::End();
        first = last;
    }
    ImGui::PopStyleVar(4);
    ImGui::PopStyleColor(2);
}

void UnitFrames::DrawPage()
{
    using namespace GwUi;
    const bool gw2 = settings.style == 1;

    BeginCard("Frames", ICON_FA_USERS);
    Toggle("Show unit frames", &settings.visible, "Master switch for the party frames.");
    Choice("Style", &settings.style, style_names, 2);
    Toggle("Group 1: you and your first 3 heroes", &settings.show_group_1);
    Toggle("Group 2: the next four", &settings.show_group_2, "Your remaining heroes, then the other players in your party and their heroes.");
    Toggle("Group 3: the four after that", &settings.show_group_3, "Only filled in larger parties.");
    Toggle("Pets", &settings.show_pets, "Your pet and any other pets in the party.");
    Toggle("Allies", &settings.show_allies, "Allied spirits, minions and NPC allies, in a separate group.");
    SliderFloat("Spacing", &settings.spacing, 0.f, 40.f, "%.0f px");
    Toggle("Hide in outposts", &settings.hide_in_outpost);
    Toggle("Show the game's Party window (P)", &settings.show_native_party_window,
           "Allow the native Party window in towns and explorable areas. Turning this on restores the window if the Companion hid it.");
    Toggle("Lock position", &settings.lock_move, "Left-click a frame to target. Drag a frame to move its group, unless this is on. Every group moves on its own.");
    Toggle("Highlight the current target", &settings.highlight_target);
    EndCard();

    BeginCard(gw2 ? "Portraits" : "Frame size", ICON_FA_IMAGE);
    if (gw2) {
        SliderFloat("Portrait size", &settings.portrait_size, 30.f, 160.f, "%.0f px");
        Toggle("Show names on portraits", &settings.show_names, "Hover a portrait for the name, level and health either way.");
        Toggle("Profession icons", &settings.show_profession_icons, "The secondary profession icon in the left panel.");
    }
    else {
        SliderFloat("Frame width", &settings.frame_width, 80.f, 500.f, "%.0f px");
        SliderFloat("Frame height", &settings.frame_height, 20.f, 120.f, "%.0f px");
        Toggle("Profession icons", &settings.show_profession_icons);
    }
    EndCard();

    BeginCard("Bars and text", ICON_FA_HEART);
    Toggle("Smooth health changes", &settings.smooth_health);
    if (gw2) {
        Toggle("Color health by amount", &settings.dynamic_health_color, "Green while healthy, orange around the middle and red when low, like Guild Wars 2. Off uses the colors below.");
    }
    if (!gw2 || !settings.dynamic_health_color) {
        Toggle("Profession colors", &settings.class_colors, "Off uses the single health color below; make that color fully transparent for a green to red gradient.");
    }
    Toggle("Energy bar (your character only)", &settings.show_energy, "Guild Wars only reports energy for your own character, not for heroes.");
    SliderFloat("Energy bar height", &settings.energy_height, 2.f, 20.f, "%.0f px");
    Choice("Health text", &settings.health_text, health_text_names, 4, "Heroes' health is shown in points only once it can be worked out; until then it falls back to percent.");
    SliderFloat("Text size", &settings.text_scale, 0.6f, 2.f, "%.2f");
    EndCard();

    BeginCard("Profession colours", ICON_FA_PALETTE);
    static constexpr const char* profession_names[] = {"Warrior", "Ranger", "Monk", "Necromancer", "Mesmer", "Elementalist", "Assassin", "Ritualist", "Paragon", "Dervish"};
    for (size_t i = 0; i < std::size(profession_names); i++) {
        ColorRow(profession_names[i], &settings.profession_colors[i].value);
    }
    EndCard();

    BeginCard("Buffs and debuffs", ICON_FA_MAGIC);
    Toggle("Show conditions and hexes", &settings.show_debuffs);
    Toggle("Show enchantments, stances and other buffs", &settings.show_boons, "Three rows: buffs that run out within a minute, then buffs that last or have no timer, then conditions and hexes.");
    SliderFloat("Icon size", &settings.aura_size, 10.f, 48.f, "%.0f px");
    Toggle("Fade when about to expire", &settings.debuff_timers, "Icons with under 3 seconds left fade out and back in.");
    EndCard();

    if (gw2) {
        BeginCard("Portrait background", ICON_FA_CLOUD);
        Toggle("Tint by profession", &settings.tint_by_profession);
        if (!settings.tint_by_profession) {
            ColorRow("Tile color", &settings.tile_color.value);
        }
        SliderFloat("Tile brightness", &settings.tile_brightness, 0.f, 1.5f);
        SliderFloat("Tile opacity", &settings.tile_opacity, 0.f, 1.f);
        Choice("Cloud pattern", &settings.cloud_pattern, cloud_pattern_names, 3);
        SliderFloat("Cloud opacity", &settings.cloud_opacity, 0.f, 1.f);
        SliderFloat("Cloud brightness", &settings.cloud_brightness, 0.f, 2.f);
        SliderFloat("Cloud zoom", &settings.cloud_zoom, 1.f, 4.f, "%.2f", "Zooms into the pattern for larger, softer clouds.");
        SliderFloat("Cloud position X", &settings.cloud_offset_x, 0.f, 1.f, "%.2f", "Only matters while the zoom is above 1.");
        SliderFloat("Cloud position Y", &settings.cloud_offset_y, 0.f, 1.f, "%.2f", "Only matters while the zoom is above 1.");
        Toggle("Mirror every other tile", &settings.cloud_alternate, "Flips the pattern on alternate frames so neighbouring tiles do not look identical.");
        if (Button(ICON_FA_UNDO "  Reset portrait background")) {
            const UnitFrames::Options defaults;
            settings.tint_by_profession = defaults.tint_by_profession;
            settings.tile_color = defaults.tile_color;
            settings.tile_brightness = defaults.tile_brightness;
            settings.tile_opacity = defaults.tile_opacity;
            settings.cloud_pattern = defaults.cloud_pattern;
            settings.cloud_opacity = defaults.cloud_opacity;
            settings.cloud_brightness = defaults.cloud_brightness;
            settings.cloud_zoom = defaults.cloud_zoom;
            settings.cloud_offset_x = defaults.cloud_offset_x;
            settings.cloud_offset_y = defaults.cloud_offset_y;
            settings.cloud_alternate = defaults.cloud_alternate;
        }
        EndCard();
    }

    BeginCard("Colors", ICON_FA_PALETTE);
    if (!gw2) {
        ColorRow("Background", &settings.background_color.value);
    }
    ColorRow(gw2 ? "Health bar outline" : "Border", &settings.border_color.value);
    ColorRow("Target outline", &settings.target_color.value);
    ColorRow("Energy", &settings.energy_color.value);
    if (!gw2 || !settings.dynamic_health_color) {
        ColorRow("Health", &settings.health_color.value);
    }
    EndCard();
}
