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

    // Each button is a coloured tile like a Guild Wars 2 skill, with the painted icon on it
    struct Behaviour {
        const char* asset;
        GW::HeroBehavior behavior;
        const char* title;
        const char* text;
        ImU32 top;
        ImU32 bottom;
    };

    const Behaviour behaviours[3] = {
        {"gw2/map/weapons.png", GW::HeroBehavior::Fight, "Fight", "Your pet attacks enemies on its own.", IM_COL32(168, 48, 36, 255), IM_COL32(84, 16, 14, 255)},
        {"gw2/map/armor.png", GW::HeroBehavior::Guard, "Guard", "Your pet stays near you and fights what comes to you.", IM_COL32(70, 106, 158, 255), IM_COL32(26, 42, 76, 255)},
        {"gw2/map/flag.png", GW::HeroBehavior::AvoidCombat, "Avoid combat", "Your pet keeps out of fights.", IM_COL32(84, 148, 100, 255), IM_COL32(26, 64, 46, 255)},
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

    // The pet's health bar painted like the target frame's: a feathered grainy fill that ends like a brush stroke, over a
    // faded track. In the proportions of Guild Wars 2's: a quarter of the height of a button.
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
        const ImU32 color = dead ? IM_COL32(120, 120, 120, 255) : IM_COL32(204, 30, 26, 255);
        const ImU32 bed = IM_COL32(8, 6, 5, 175);
        const ImU32 clear = IM_COL32(8, 6, 5, 0);
        draw_list->AddRectFilled(min, {min.x + width * 0.9f, max.y}, bed);
        draw_list->AddRectFilledMultiColor({min.x + width * 0.9f, min.y}, max, bed, clear, clear, bed);
        if (track && *track) {
            draw_list->AddImage(*track, min, {min.x + width * 1.1f, max.y});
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

    // The closest Guild Wars 2 pet for each Guild Wars species: its portrait, the head standing out of a tile
    struct Likeness {
        std::string_view species;
        uint32_t picture;
    };

    constexpr Likeness likenesses[] = {
        {"albino rat", 3772540}, {"black bear", 52578}, {"black moa", 52565}, {"black wolf", 52590}, {"crocodile", 52570}, {"hyena", 52588},
        {"iguana", 1128510}, {"jahai rat", 3772540}, {"jingle bear", 52543}, {"lion", 1769879}, {"lioness", 52535}, {"lurker", 52612},
        {"lynx", 52539}, {"melandru's stalker", 52576}, {"moss spider", 52598}, {"panda", 52580}, {"polar bear", 52580}, {"racing beetle", 52584},
        {"reef lurker", 52574}, {"tiger", 1128514}, {"warthog", 52606}, {"white tiger", 2604596}, {"white wolf", 52549}, {"wolf", 52590},
        {"black widow", 52604}, {"crane", 52596}, {"dune lizard", 52547}, {"flamingo", 52563}, {"moa bird", 52559}, {"mountain eagle", 52594},
        {"phoenix", 2604594}, {"rainbow phoenix", 2604594}, {"raven", 52553}, {"white crab", 2604598}, {"white moa", 52561},
        {"white jingle moa", 52561}, {"hound of balthazar", 52541},
    };

    // Pets are named like "Pet - Dire Flamingo": take the longest species the name ends with
    IDirect3DTexture9** GuildWars2Picture(const std::string& agent_name)
    {
        std::string lower = agent_name;
        std::ranges::transform(lower, lower.begin(), [](const char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
        uint32_t best = 0;
        size_t best_length = 0;
        for (const auto& [species, picture] : likenesses) {
            if (species.size() <= best_length || species.size() > lower.size() || !lower.ends_with(species)) {
                continue;
            }
            const auto start = lower.size() - species.size();
            if (start == 0 || lower[start - 1] == ' ') {
                best = picture;
                best_length = species.size();
            }
        }
        return best ? Textures::FromAsset(std::format("gw2/pets/{}.png", best)) : nullptr;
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
    // measured on Guild Wars 2's own panel, with a button as 1: the bar is 4.35 long and sits 0.1 below the buttons, which
    // almost touch (0.03 apart). The bar here is about 130 long, which makes a button 30.
    const auto button = std::round(30.f * scale);
    const auto gap = std::max(1.f, std::round(1.5f * scale));
    const auto bar_gap = std::round(4.f * scale);
    const auto bar_height = std::round(11.f * scale);
    const auto height = button + bar_gap + bar_height;
    const auto left = anchor.x;
    const auto picture_gw2 = options.gw2_portraits ? GuildWars2Picture(name) : nullptr;
    const bool gw2_portrait = picture_gw2 && *picture_gw2;
    // Guild Wars 2's portrait is a tile with the head standing out of it; the tile is about this share of the picture
    constexpr float tile_left = 0.19f;
    constexpr float tile_right = 0.63f;
    constexpr float tile_bottom = 0.78f;
    constexpr float tile_height = 0.52f;
    constexpr float aspect = 192.f / 154.f;
    const auto picture_height = height / tile_height;
    const auto picture_width = picture_height * aspect;
    const auto picture_x = left + width - std::round(30.f * scale) - tile_right * picture_width;
    const auto portrait = gw2_portrait ? std::round(left + width - std::round(30.f * scale) - (picture_x + tile_left * picture_width)) : height;
    const auto top = std::round(anchor.y - options.raise * scale - height);
    const auto font = Fonts::Quest();

    // the three behaviours, the one in force lit
    for (int i = 0; i < 3; i++) {
        const auto& item = behaviours[i];
        const ImVec2 min{left + static_cast<float>(i) * (button + gap), top};
        const ImVec2 max{min.x + button, min.y + button};
        const bool active = pet->behavior == item.behavior;
        const bool hovered = Hovering(min, max);
        const auto dim = [active](const ImU32 color) { return active ? color : GwUi::Lerp(color, IM_COL32(18, 16, 14, 255), 0.2f); };
        draw_list->AddRectFilled({min.x - 1.5f * scale, min.y - 1.5f * scale}, {max.x + 1.5f * scale, max.y + 1.5f * scale}, active ? IM_COL32(244, 208, 120, 255) : IM_COL32(6, 5, 5, 240));
        draw_list->AddRectFilledMultiColor(min, max, dim(item.top), dim(item.top), dim(item.bottom), dim(item.bottom));
        if (const auto icon = Textures::FromAsset(item.asset); icon && *icon) {
            const auto inset = 3.f * scale;
            draw_list->AddImage(*icon, {min.x + inset, min.y + inset}, {max.x - inset, max.y - inset}, {0.f, 0.f}, {1.f, 1.f}, active || hovered ? IM_COL32_WHITE : IM_COL32(214, 210, 204, 255));
        }
        draw_list->AddRect({min.x + 1.f, min.y + 1.f}, {max.x - 1.f, max.y - 1.f}, IM_COL32(255, 240, 210, active ? 90 : 40));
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
    const ImVec2 bar_min{left, top + button + bar_gap};
    const auto bar_width = width - portrait - std::round(5.f * scale) - (gw2_portrait ? std::round(30.f * scale) : 0.f);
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
    const auto text_size = 13.5f * scale;
    const auto text_width = font->CalcTextSizeA(text_size, FLT_MAX, 0.f, number).x;
    Text(draw_list, text_size, {bar_min.x + (bar_width - text_width) / 2.f, bar_min.y + (bar_height - text_size) / 2.f - 1.f}, IM_COL32(244, 232, 226, 255), number, font);

    // the portrait, which targets the pet when clicked
    const bool dead_pet = dead;
    const auto tint = dead_pet ? IM_COL32(120, 120, 120, 255) : IM_COL32_WHITE;
    ImVec2 portrait_min;
    ImVec2 portrait_max;
    if (gw2_portrait) {
        // the picture's tile sits level with the bar's bottom, the head reaching out over the top and to the right
        const auto picture_y = top + height - tile_bottom * picture_height;
        portrait_min = {picture_x + tile_left * picture_width, top};
        portrait_max = {picture_x + tile_right * picture_width, top + height};
        draw_list->AddImage(*picture_gw2, {picture_x, picture_y}, {picture_x + picture_width, picture_y + picture_height}, {0.f, 0.f}, {1.f, 1.f}, tint);
    }
    else {
        // for an animal without a likeness, the Guild Wars portrait in a dark painted frame
        portrait_min = {left + width - portrait, top};
        portrait_max = {portrait_min.x + portrait, top + height};
        static IDirect3DTexture9** paint = nullptr;
        if (!paint) {
            paint = Textures::FromAsset("gw2/panel.png");
        }
        draw_list->AddRectFilled(portrait_min, portrait_max, IM_COL32(16, 14, 13, 240));
        if (paint && *paint) {
            draw_list->AddImage(*paint, portrait_min, portrait_max, {0.f, 0.f}, GwUi::UvCrop(*paint, {portrait, height}), IM_COL32(255, 255, 255, 120));
        }
        GwUi::HudFrame(draw_list, portrait_min, portrait_max, scale);
        if (const auto picture = UnitFrames::PetPortrait(name); picture && *picture) {
            const auto reach = std::round(height * 0.3f);
            const ImVec2 box_min{portrait_min.x + 2.f * scale, portrait_min.y - reach};
            const ImVec2 box_max{portrait_max.x - 2.f * scale, portrait_max.y - 2.f * scale};
            draw_list->AddImage(*picture, box_min, box_max, {0.f, 0.f}, GwUi::UvCrop(*picture, {box_max.x - box_min.x, box_max.y - box_min.y}), tint);
        }
        else {
            const auto glyph = height * 0.5f;
            const auto extent = Fonts::Main()->CalcTextSizeA(glyph, FLT_MAX, 0.f, ICON_FA_PAW);
            draw_list->AddText(Fonts::Main(), glyph, {portrait_min.x + (portrait - extent.x) / 2.f, portrait_min.y + (height - extent.y) / 2.f}, IM_COL32(150, 140, 120, 255), ICON_FA_PAW);
        }
    }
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
    Toggle("Guild Wars 2 pet portraits", &options.gw2_portraits, "The Guild Wars 2 pet that looks most like yours. Switching this off uses the Guild Wars portrait instead.");
    Toggle("Leave my pet out of the unit frames", &options.hide_unit_frame, "The pet bar already shows it. Other pets in the party keep their frames.");
    SliderFloat("Raise", &options.raise, 0.f, 100.f, "%.0f px", "Further above the energy diamonds.");
    EndCard();
}
