#include "../core/Common.h"

#include <GWCA/Context/WorldContext.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Hero.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/PartyMgr.h>

#include "../core/EncString.h"
#include "../core/Fonts.h"
#include "../core/GameData.h"
#include "../core/Settings.h"
#include "../core/Textures.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "ActionBar.h"
#include "PetBar.h"
#include "UnitFrames.h"

namespace {
    PetBar::Options options;

    std::unique_ptr<EncString> pet_name;
    std::wstring pet_name_encoded;

    struct Behaviour {
        const char* asset;
        GW::HeroBehavior behavior;
        const char* title;
        const char* text;
    };

    const Behaviour behaviours[3] = {
        {"gw2/pet/fight.png", GW::HeroBehavior::Fight, "Fight", "Your pet attacks enemies on its own."},
        {"gw2/pet/guard.png", GW::HeroBehavior::Guard, "Guard", "Your pet stays near you and fights what comes to you."},
        {"gw2/pet/avoid.png", GW::HeroBehavior::AvoidCombat, "Avoid combat", "Your pet keeps out of fights."},
    };

    const GW::PetInfo* OwnPet()
    {
        const auto self = GW::Agents::GetControlledCharacterId();
        if (!self) {
            return nullptr;
        }
        const auto pet = GW::PartyMgr::GetPetInfo(self);
        if (!pet || !pet->agent_id) {
            return nullptr;
        }
        const auto agent = GW::Agents::GetAgentByID(pet->agent_id);
        return agent && agent->GetIsLivingType() ? pet : nullptr;
    }

    // Guild Wars 2's lettering, as on the target frame: Trebuchet with a soft dark shadow
    void Text(ImDrawList* draw_list, const float size, const ImVec2& at, const ImU32 color, const char* text, ImFont* font)
    {
        const ImVec2 pos{std::floor(at.x), std::floor(at.y)};
        for (const auto& offset : {ImVec2(-1.f, 0.f), ImVec2(1.f, 0.f), ImVec2(0.f, -1.f), ImVec2(0.f, 1.f), ImVec2(1.f, 1.f), ImVec2(-1.f, -1.f), ImVec2(1.f, -1.f), ImVec2(-1.f, 1.f)}) {
            draw_list->AddText(font, size, {pos.x + offset.x, pos.y + offset.y}, IM_COL32(16, 4, 2, 120), text);
        }
        draw_list->AddText(font, size, {pos.x + 1.f, pos.y + 2.f}, IM_COL32(0, 0, 0, 130), text);
        draw_list->AddText(font, size, pos, color, text);
    }

    // Whether the mouse is over a part of the bar; while it is, clicks are ours and do not reach the game
    bool Hovering(const ImVec2& min, const ImVec2& max)
    {
        if (ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow) || ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
            return false;
        }
        const auto mouse = ImGui::GetMousePos();
        const bool hovered = mouse.x >= min.x && mouse.x < max.x && mouse.y >= min.y && mouse.y < max.y;
        if (hovered) {
            ImGui::SetNextFrameWantCaptureMouse(true);
        }
        return hovered;
    }

    void Tooltip(const std::function<void()>& contents)
    {
        ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0, 0, 0, 224));
        ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(157, 157, 157, 255));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
        ImGui::BeginTooltip();
        contents();
        ImGui::EndTooltip();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);
    }

    // The health bar as the target frame paints it, in red: the grainy fill over a faded track
    void DrawHealthBar(ImDrawList* draw_list, const ImVec2& min, const float width, const float height, const float health, const bool dead)
    {
        static IDirect3DTexture9** fill = nullptr;
        static IDirect3DTexture9** fill_end = nullptr;
        static IDirect3DTexture9** track = nullptr;
        if (!fill) {
            fill = Textures::FromAsset("gw2/target/fill.png");
            fill_end = Textures::FromAsset("gw2/target/fill_end.png");
            track = Textures::FromAsset("gw2/target/track.png");
        }
        const ImVec2 max{min.x + width, min.y + height};
        const ImU32 color = dead ? IM_COL32(110, 110, 110, 255) : IM_COL32(178, 40, 30, 255);
        draw_list->AddRectFilled(min, max, IM_COL32(8, 6, 5, 190));
        if (track && *track) {
            draw_list->AddImage(*track, min, max);
        }
        if (health <= 0.f) {
            return;
        }
        if (!(fill && *fill && fill_end && *fill_end)) {
            draw_list->AddRectFilled(min, {min.x + width * health, max.y}, color);
            return;
        }
        const auto end_width = std::min(width, height * 24.f / 30.f);
        const auto reach = min.x + std::max(end_width, width * health);
        const auto solid_end = std::max(min.x, reach - end_width * 0.6f);
        if (solid_end > min.x) {
            draw_list->AddImage(*fill, min, {solid_end, max.y}, {0.f, 0.f}, {(solid_end - min.x) / width, 1.f}, color);
        }
        draw_list->AddImage(*fill_end, {solid_end, min.y}, {solid_end + end_width, max.y}, {0.f, 0.f}, {1.f, 1.f}, color);
    }

    std::string WithCommas(const uint32_t value)
    {
        auto digits = std::to_string(value);
        for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3) {
            digits.insert(static_cast<size_t>(at), ",");
        }
        return digits;
    }
} // namespace

void PetBar::Init()
{
    Settings::Register("Pet Bar", &options);
    CompanionWindow::RegisterPage("Pet Bar", ICON_FA_PAW, "Your pet's behaviour, health and portrait above the action bar", [this] { DrawPage(); }, 15.f);
}

bool PetBar::ReplacesUnitFrame()
{
    return options.visible && options.hide_unit_frame && OwnPet();
}

void PetBar::Draw(IDirect3DDevice9*)
{
    visible = options.visible;
    if (!options.visible || GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        return;
    }
    const auto pet = OwnPet();
    if (!pet) {
        return;
    }
    const auto agent = static_cast<const GW::AgentLiving*>(GW::Agents::GetAgentByID(pet->agent_id));
    ImVec2 anchor;
    float width = 0.f;
    float scale = 1.f;
    if (!agent || !ActionBar::LeftHalfAnchor(anchor, width, scale)) {
        return;
    }
    const auto encoded = GW::Agents::GetAgentEncName(pet->agent_id);
    if (!encoded) {
        pet_name.reset();
        pet_name_encoded.clear();
    }
    else if (!pet_name || pet_name_encoded != encoded) {
        pet_name_encoded = encoded;
        pet_name = std::make_unique<EncString>(encoded);
    }
    const std::string name = pet_name ? pet_name->string() : std::string();

    const auto draw_list = ImGui::GetBackgroundDrawList();
    const auto button = std::round(30.f * scale);
    const auto gap = std::round(3.f * scale);
    const auto bar_height = std::round(20.f * scale);
    const auto height = button + gap + bar_height;
    const auto portrait = height;
    const auto left = anchor.x;
    const auto top = std::round(anchor.y - options.raise * scale - height);
    const auto font = Fonts::Quest();

    // the three behaviours, the one in force lit
    for (int i = 0; i < 3; i++) {
        const auto& item = behaviours[i];
        const ImVec2 min{left + static_cast<float>(i) * (button + gap), top};
        const ImVec2 max{min.x + button, min.y + button};
        const bool active = pet->behavior == item.behavior;
        const bool hovered = Hovering(min, max);
        draw_list->AddRectFilled({min.x - 2.f * scale, min.y - 2.f * scale}, {max.x + 2.f * scale, max.y + 2.f * scale}, active ? IM_COL32(236, 200, 112, 255) : IM_COL32(0, 0, 0, 225));
        draw_list->AddRectFilled(min, max, active ? IM_COL32(58, 46, 24, 245) : IM_COL32(22, 20, 18, 240));
        if (const auto icon = Textures::FromAsset(item.asset); icon && *icon) {
            const auto inset = 2.f * scale;
            draw_list->AddImage(*icon, {min.x + inset, min.y + inset}, {max.x - inset, max.y - inset}, {0.f, 0.f}, {1.f, 1.f}, active || hovered ? IM_COL32_WHITE : IM_COL32(200, 196, 190, 255));
        }
        if (hovered) {
            draw_list->AddRectFilled(min, max, IM_COL32(255, 255, 255, 30));
            Tooltip([&item] {
                ImGui::TextColored({0.96f, 0.84f, 0.45f, 1.f}, "%s", item.title);
                ImGui::TextUnformatted(item.text);
            });
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                const auto owner = GW::Agents::GetControlledCharacterId();
                const auto behavior = item.behavior;
                GW::GameThread::Enqueue([owner, behavior] { GW::PartyMgr::SetPetBehavior(owner, behavior); });
            }
        }
    }

    // health, with the number in it
    const ImVec2 bar_min{left, top + button + gap};
    const auto bar_width = width - portrait - std::round(5.f * scale);
    const auto health = std::clamp(agent->hp, 0.f, 1.f);
    const bool dead = agent->GetIsDead() || agent->hp <= 0.f;
    DrawHealthBar(draw_list, bar_min, bar_width, bar_height, health, dead);
    const auto max_hp = GameData::MaxHp(agent);
    char number[24];
    if (max_hp) {
        snprintf(number, sizeof(number), "%s", WithCommas(static_cast<uint32_t>(std::ceil(health * static_cast<float>(max_hp)))).c_str());
    }
    else {
        snprintf(number, sizeof(number), "%.0f%%", std::ceil(health * 100.f));
    }
    const auto text_size = 14.5f * scale;
    const auto text_width = font->CalcTextSizeA(text_size, FLT_MAX, 0.f, number).x;
    Text(draw_list, text_size, {bar_min.x + (bar_width - text_width) / 2.f, bar_min.y + (bar_height - text_size) / 2.f - 1.f}, IM_COL32(244, 232, 226, 255), number, font);

    // the portrait, which targets the pet when clicked
    const ImVec2 portrait_min{left + width - portrait, top};
    const ImVec2 portrait_max{portrait_min.x + portrait, portrait_min.y + portrait};
    draw_list->AddRectFilled(portrait_min, portrait_max, IM_COL32(14, 12, 11, 235));
    if (const auto picture = UnitFrames::PetPortrait(name); picture && *picture) {
        const auto uv1 = GwUi::UvCrop(*picture, {portrait, portrait});
        draw_list->AddImage(*picture, portrait_min, portrait_max, {0.f, 0.f}, uv1, dead ? IM_COL32(120, 120, 120, 255) : IM_COL32_WHITE);
    }
    else {
        const auto glyph = portrait * 0.5f;
        const auto extent = Fonts::Main()->CalcTextSizeA(glyph, FLT_MAX, 0.f, ICON_FA_PAW);
        draw_list->AddText(Fonts::Main(), glyph, {portrait_min.x + (portrait - extent.x) / 2.f, portrait_min.y + (portrait - extent.y) / 2.f}, IM_COL32(150, 140, 120, 255), ICON_FA_PAW);
    }
    GwUi::HudFrame(draw_list, portrait_min, portrait_max, scale);
    if (Hovering(portrait_min, portrait_max)) {
        draw_list->AddRectFilled(portrait_min, portrait_max, IM_COL32(255, 255, 255, 26));
        Tooltip([&name] {
            ImGui::TextColored({0.96f, 0.84f, 0.45f, 1.f}, "%s", name.empty() ? "Your pet" : name.c_str());
            ImGui::TextUnformatted("Click to target it.");
        });
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            const auto id = pet->agent_id;
            GW::GameThread::Enqueue([id] { GW::Agents::ChangeTarget(id); });
        }
    }
}

void PetBar::DrawPage()
{
    using namespace GwUi;
    BeginCard("Pet bar", ICON_FA_PAW);
    Toggle("Show the pet bar", &options.visible, "Your own pet only, above the left half of the action bar: fight, guard or avoid combat, its health, and its portrait.");
    Toggle("Leave my pet out of the unit frames", &options.hide_unit_frame, "The pet bar already shows it. Other pets in the party keep their frames.");
    SliderFloat("Raise", &options.raise, 0.f, 100.f, "%.0f px", "Further above the energy diamonds.");
    EndCard();
}
