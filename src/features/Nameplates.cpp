#include "../core/Common.h"
#include "Nameplates.h"

#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Utilities/Hook.h>

#include "../core/GameData.h"
#include "../core/Settings.h"
#include "../core/WorldView.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "../ui/TextSizes.h"
#include "TargetFrame.h"

struct NameplateOptions {
    bool enabled = true;
    bool replace_native = true;
    bool show_casts = true;
    bool show_percent = true;
    bool show_level = true;
    bool stack = true;
    float width = 134.f;
    float health_height = 11.f;
    float scale = 1.f;
    Colors::SettingColor enemy = IM_COL32(178, 52, 48, 255);
    Colors::SettingColor caster = IM_COL32(146, 83, 190, 255);
    Colors::SettingColor boss = IM_COL32(197, 116, 49, 255);
};

namespace {
    NameplateOptions options;

    struct RenderedTags {
        std::vector<uint32_t> ids;
        GW::Constants::MapID map{};
        ULONGLONG time = 0;
    };

    std::mutex tags_mutex;
    RenderedTags rendered;
    std::vector<uint32_t> suppressed;
    GW::HookEntry native_entry;
    GW::Constants::MapID native_map{};
    std::map<std::wstring, EncString, std::less<>> names;

    bool CanShow()
    {
        const auto area = GW::Map::GetCurrentMapInfo();
        return options.enabled && area && !area->GetIsPvP() &&
               GW::Map::GetInstanceType() == GW::Constants::InstanceType::Explorable &&
               GW::Map::GetIsMapLoaded() && !GW::Map::GetIsInCinematic() &&
               !GW::UI::GetIsWorldMapShowing() && GW::UI::GetIsUIDrawn();
    }

    void OnNativeTag(GW::HookStatus* status, GW::UI::UIMessage message, void* data, void*)
    {
        std::scoped_lock lock(tags_mutex);
        if (message == GW::UI::UIMessage::kMapLoaded) {
            rendered = {};
            suppressed.clear();
            return;
        }
        if (!data || !options.replace_native || !options.enabled) {
            return;
        }
        auto& tag = *static_cast<GW::UI::AgentNameTagInfo*>(data);
        const bool covered = std::ranges::binary_search(suppressed, tag.agent_id) ||
                             (rendered.map == GW::Map::GetMapID() && GetTickCount64() - rendered.time < 200 &&
                              std::ranges::binary_search(rendered.ids, tag.agent_id));
        if (!covered) {
            return;
        }
        if (message == GW::UI::UIMessage::kShowAgentNameTag) {
            status->blocked = true;
        }
        else {
            // If the game updates a tag that already exists, let its update clear the text.
            static wchar_t empty[] = L"";
            tag.name_enc = empty;
            tag.extra_info_enc = nullptr;
            tag.text_color &= 0x00ffffff;
            tag.extra_info_color &= 0x00ffffff;
            tag.background_alpha = 0;
            tag.underline = 0;
        }
    }

    bool WantsPlate(const GW::AgentLiving& agent, const float distance_sq)
    {
        using namespace GW;
        return agent.allegiance == Constants::Allegiance::Enemy && agent.GetIsAlive() &&
               !agent.GetIsDeadByTypeMap() && distance_sq <= Constants::SqrRange::Compass;
    }

    ImU32 HealthColor(const GW::AgentLiving& agent)
    {
        using GW::Constants::Profession;
        switch (static_cast<Profession>(agent.primary)) {
            case Profession::Mesmer:
            case Profession::Elementalist:
            case Profession::Necromancer:
            case Profession::Ritualist:
                return options.caster.value;
            default:
                return agent.GetHasBossGlow() ? options.boss.value : options.enemy.value;
        }
    }

    struct Plate {
        uint32_t id;
        ImVec2 anchor;
        float distance_sq;
        float health;
        ImU32 color;
        unsigned level;
        bool target;
        bool boss;
        std::optional<TargetFrame::ActiveCast> cast;
        const std::string* name;
    };

    struct Bounds {
        ImVec2 min, max;

        bool Overlaps(const Bounds& other) const
        {
            return min.x < other.max.x && max.x > other.min.x && min.y < other.max.y && max.y > other.min.y;
        }
    };

    void Lettering(ImDrawList* list, ImFont* font, float size, ImVec2 at, float width, ImU32 color, const std::string& words)
    {
        list->PushClipRect({at.x - 1.f, at.y - 1.f}, {at.x + width, at.y + size + 2.f}, true);
        list->AddText(font, size, {at.x + 1.f, at.y + 1.f}, IM_COL32(0, 0, 0, 245), words.c_str());
        list->AddText(font, size, at, color, words.c_str());
        list->PopClipRect();
    }

    void Meter(ImDrawList* list, ImVec2 min, ImVec2 max, float fraction, ImU32 fill)
    {
        list->AddRectFilled({min.x - 1.f, min.y - 1.f}, {max.x + 1.f, max.y + 1.f}, IM_COL32(10, 9, 9, 245));
        list->AddRectFilled(min, max, IM_COL32(43, 35, 38, 233));
        if (fraction > 0.f) {
            const ImVec2 end{min.x + fraction * (max.x - min.x), max.y};
            list->AddRectFilled(min, end, fill);
            list->AddRectFilledMultiColor(min, end, IM_COL32(255, 246, 230, 34), IM_COL32(255, 246, 230, 34),
                                         IM_COL32(11, 6, 9, 53), IM_COL32(11, 6, 9, 53));
        }
    }

    struct Layout {
        float scale, name, health, cast, percent;
    };

    void StackAbove(Bounds& box, const std::vector<Bounds>& occupied, const float gap)
    {
        const float height = box.max.y - box.min.y;
        // Moving up clears at least one plate per pass, but can encounter a plate
        // that was already checked farther up the screen.
        for (size_t step = 0; step < occupied.size(); ++step) {
            bool moved = false;
            for (const auto& other : occupied) {
                if (box.Overlaps(other)) {
                    box.max.y = other.min.y - gap;
                    box.min.y = box.max.y - height;
                    moved = true;
                }
            }
            if (!moved) {
                break;
            }
        }
    }

    void PaintPlate(ImDrawList* list, const Plate& plate, const Bounds& box, const Layout& size)
    {
        const auto left = box.min.x;
        const auto right = box.max.x;
        const auto width = right - left;
        const auto top = box.min.y;
        auto* font = Fonts::Quest();
        const ImU32 gold = IM_COL32(248, 215, 146, 255);
        const auto level = options.show_level && plate.level ? std::to_string(plate.level) : std::string{};
        const float level_width = level.empty() ? 0.f : font->CalcTextSizeA(size.name, FLT_MAX, 0.f, level.c_str()).x + 5.f * size.scale;
        const auto name_left = left + (plate.boss ? 12.f * size.scale : 0.f);
        if (plate.boss) {
            const ImVec2 at{left + 4.f * size.scale, top + size.name * 0.53f};
            const auto corner = 3.5f * size.scale;
            list->AddQuadFilled({at.x, at.y - corner}, {at.x + corner, at.y}, {at.x, at.y + corner}, {at.x - corner, at.y}, gold);
        }
        Lettering(list, plate.target ? Fonts::QuestBold() : font, size.name, {name_left, top},
                  right - level_width - name_left, plate.target ? gold : IM_COL32(243, 230, 219, 255), *plate.name);
        if (!level.empty()) {
            Lettering(list, font, size.name, {right - level_width + 5.f * size.scale, top}, level_width, gold, level);
        }

        const float y = top + size.name + 2.f * size.scale;
        Meter(list, {left, y}, {right, y + size.health}, plate.health, plate.color);
        if (plate.target) {
            list->AddRect({left - 2.f * size.scale, y - 2.f * size.scale},
                          {right + 2.f * size.scale, y + size.health + 2.f * size.scale}, gold);
        }
        if (options.show_percent) {
            const auto percent = std::format("{}%", static_cast<int>(std::lround(plate.health * 100.f)));
            const float wide = font->CalcTextSizeA(size.percent, FLT_MAX, 0.f, percent.c_str()).x;
            Lettering(list, font, size.percent, {right - wide - 4.f * size.scale, y + (size.health - size.percent) / 2.f},
                      wide + size.scale, IM_COL32_WHITE, percent);
        }

        if (plate.cast) {
            const float cast_y = y + size.health + 4.f * size.scale;
            const auto side = size.cast;
            const ImVec2 tile_end{left + side, cast_y + side};
            list->AddRectFilled({left, cast_y}, tile_end, IM_COL32(18, 12, 9, 245));
            const auto icon = GameData::SkillIcon(plate.cast->skill);
            if (icon && *icon) {
                list->AddImage(*icon, {left + 1.f, cast_y + 1.f}, {tile_end.x - 1.f, tile_end.y - 1.f});
            }
            const float cast_left = tile_end.x + 3.f * size.scale;
            const float cast_text = size.cast - 5.f * size.scale;
            const auto interrupted = plate.cast->interrupted;
            const auto skill_name = interrupted ? "Interrupted" : GameData::SkillName(plate.cast->skill)->string();
            const auto remaining = interrupted ? std::string{} : std::format("{:.1f}", plate.cast->remaining);
            const auto time_width = font->CalcTextSizeA(cast_text, FLT_MAX, 0.f, remaining.c_str()).x;
            list->AddRectFilled({cast_left - 1.f, cast_y - 1.f}, {right + 1.f, cast_y + side}, IM_COL32(23, 16, 13, 230));
            const auto label_color = interrupted ? IM_COL32(255, 164, 151, 255) : gold;
            const auto meter_color = interrupted ? IM_COL32(193, 65, 66, 255) : IM_COL32(231, 153, 63, 255);
            Lettering(list, font, cast_text, {cast_left + size.scale, cast_y}, width - side - time_width - 8.f * size.scale, label_color, skill_name);
            if (!remaining.empty()) {
                Lettering(list, font, cast_text, {right - time_width - size.scale, cast_y}, time_width + size.scale, IM_COL32_WHITE, remaining);
            }
            Meter(list, {cast_left, cast_y + side - 4.f * size.scale}, {right, cast_y + side}, plate.cast->progress, meter_color);
        }
    }

    void DrawSettings()
    {
        using namespace GwUi;
        BeginCard("Hostile nameplates", ICON_FA_CROSSHAIRS);
        Toggle("Show hostile nameplates", &options.enabled, "Show enemies within compass range in PvE explorable areas.");
        Toggle("Replace native enemy tags", &options.replace_native, "Hide native enemy tags within the Companion's nameplate range.");
        Toggle("Stack overlapping plates", &options.stack, "Give the current target and casting enemies room first.");
        Toggle("Show enemy levels", &options.show_level);
        Toggle("Show health percentage", &options.show_percent);
        Toggle("Show active casts", &options.show_casts);
        SliderFloat("Size", &options.scale, 0.7f, 1.8f);
        SliderFloat("Bar width", &options.width, 90.f, 240.f, "%.0f px");
        SliderFloat("Bar height", &options.health_height, 7.f, 23.f, "%.0f px");
        ColorRow("Enemy health", &options.enemy.value);
        ColorRow("Caster health", &options.caster.value);
        ColorRow("Boss health", &options.boss.value);
        EndCard();
    }
}

void Nameplates::Init()
{
    Settings::Register("Nameplates", &options);
    CompanionWindow::RegisterPage(Name(), Icon(), "Enemy health and casts above creatures in the world", DrawSettings, 13.2f);
    using Message = GW::UI::UIMessage;
    for (const auto message : {Message::kShowAgentNameTag, Message::kSetAgentNameTagAttribs, Message::kMapLoaded}) {
        GW::UI::RegisterUIMessageCallback(&native_entry, message, OnNativeTag, 0x8000);
    }
}

void Nameplates::Update(float)
{
    const auto map = GW::Map::GetMapID();
    std::vector<uint32_t> hide, restore;
    {
        std::scoped_lock lock(tags_mutex);
        if (map != native_map || GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
            native_map = map;
            suppressed.clear();
            return;
        }
        const bool current = options.replace_native && CanShow() && rendered.map == map && GetTickCount64() - rendered.time < 200;
        if (!current && suppressed.empty()) {
            return;
        }
        const std::vector<uint32_t> empty;
        const auto& wanted = current ? rendered.ids : empty;
        if (wanted == suppressed) {
            return;
        }
        std::ranges::set_difference(wanted, suppressed, std::back_inserter(hide));
        std::ranges::set_difference(suppressed, wanted, std::back_inserter(restore));
        suppressed = wanted;
    }
    for (const auto id : hide) {
        GW::UI::SendUIMessage(GW::UI::UIMessage::kHideAgentNameTag, reinterpret_cast<void*>(static_cast<uintptr_t>(id)));
    }
    for (const auto id : restore) {
        if (const auto* agent = GW::Agents::GetAgentByID(id)) {
            GW::Agents::RefreshAgentNameTag(agent);
        }
    }
}

void Nameplates::Draw(IDirect3DDevice9*)
{
    if (!CanShow()) {
        return;
    }
    const auto projection = WorldView::MakeProjection();
    const auto agents = GW::Agents::GetAgentArray();
    const auto player = GW::Agents::GetControlledCharacter();
    if (!projection.ok || !agents || !agents->valid() || !agents->begin() || !player) {
        return;
    }
    const auto map = GW::Map::GetMapID();
    static GW::Constants::MapID last_map{};
    if (map != last_map) {
        names.clear();
        last_map = map;
    }
    const auto target = GW::Agents::GetTargetId();
    std::vector<Plate> plates;
    RenderedTags frame{{}, map, GetTickCount64()};
    static const std::string no_name;
    for (const auto* agent : *agents) {
        const auto* living = agent ? agent->GetAsAgentLiving() : nullptr;
        if (!living) {
            continue;
        }
        const float dx = living->x - player->x, dy = living->y - player->y;
        const float distance_sq = dx * dx + dy * dy;
        if (!WantsPlate(*living, distance_sq)) {
            continue;
        }
        frame.ids.push_back(living->agent_id);
        const auto height = living->height1 > 10.f && living->height1 < 500.f ? living->height1 : 100.f;
        ImVec2 anchor;
        if (!projection.Project(living->x, living->y, living->z - height, anchor) ||
            !std::isfinite(anchor.x) || !std::isfinite(anchor.y) ||
            anchor.x < 0.f || anchor.x > projection.display.x || anchor.y < 0.f || anchor.y > projection.display.y) {
            continue;
        }
        const auto* encoded = GW::Agents::GetAgentEncName(living);
        const std::string* name = &no_name;
        if (encoded && *encoded) {
            auto name_it = names.find(encoded);
            if (name_it == names.end()) {
                name_it = names.try_emplace(encoded, encoded).first;
            }
            name = &name_it->second.string();
        }
        const auto id = living->agent_id;
        plates.push_back({id, anchor, distance_sq, std::clamp(living->hp, 0.f, 1.f), HealthColor(*living),
                          living->level, id == target, living->GetHasBossGlow(),
                          options.show_casts ? TargetFrame::CastFor(id) : std::nullopt, name});
    }
    std::ranges::sort(plates, [](const Plate& a, const Plate& b) {
        return std::tuple(!a.target, !a.cast.has_value(), a.distance_sq, a.id) <
               std::tuple(!b.target, !b.cast.has_value(), b.distance_sq, b.id);
    });

    auto* list = ImGui::GetBackgroundDrawList();
    const float scale = GwUi::Scale() * options.scale;
    const float health_height = options.show_percent ? std::max(options.health_height, TextSizes::plateHealth) : options.health_height;
    const Layout size{scale, TextSizes::plateName * scale, health_height * scale, (TextSizes::plateCast + 5.f) * scale, TextSizes::plateHealth * scale};
    struct PositionedPlate {
        const Plate& plate;
        Bounds box;
        float bottom;
    };
    std::vector<Bounds> used;
    std::vector<PositionedPlate> positioned;
    for (const auto& plate : plates) {
        const float width = options.width * scale;
        const float height = size.name + size.health + 2.f * scale + (plate.cast ? size.cast + 4.f * scale : 0.f);
        const float bottom = std::max(height + 2.f, plate.anchor.y - 6.f * scale);
        const float left = std::clamp(plate.anchor.x - width / 2.f, 3.f, std::max(3.f, projection.display.x - width - 3.f));
        const Bounds anchored{{left, bottom - height}, {left + width, bottom}};
        auto box = anchored;
        if (options.stack) {
            // Try the neighbouring columns when the vertical stack would obscure the top of the screen
            // or put the label too far from the enemy. Keep the anchored plate as the last resort.
            constexpr int columns[] = {0, 1, -1, 2, -2};
            for (const int column : columns) {
                const float offset = static_cast<float>(column) * (width + 6.f * scale);
                Bounds candidate{{left + offset, anchored.min.y}, {left + width + offset, anchored.max.y}};
                if (candidate.min.x < 2.f || candidate.max.x > projection.display.x - 2.f) {
                    continue;
                }
                StackAbove(candidate, used, 4.f * scale);
                if (candidate.min.y >= 2.f && bottom - candidate.max.y <= 105.f * scale) {
                    box = candidate;
                    break;
                }
            }
        }
        used.push_back(box);
        positioned.push_back({plate, box, bottom});
    }
    for (const auto& [plate, box, bottom] : positioned) {
        if (bottom - box.max.y > 5.f * scale || plate.anchor.x < box.min.x || plate.anchor.x > box.max.x) {
            const auto x = std::clamp(plate.anchor.x, box.min.x, box.max.x);
            list->AddLine({x, box.max.y}, {plate.anchor.x, bottom}, IM_COL32(224, 206, 170, 105));
        }
    }
    for (auto it = positioned.rbegin(); it != positioned.rend(); ++it) {
        PaintPlate(list, it->plate, it->box, size);
    }
    std::ranges::sort(frame.ids);
    std::scoped_lock lock(tags_mutex);
    rendered = std::move(frame);
}

void Nameplates::Shutdown()
{
    GW::UI::RemoveUIMessageCallback(&native_entry);
    std::vector<uint32_t> restore;
    {
        std::scoped_lock lock(tags_mutex);
        rendered = {};
        restore.swap(suppressed);
    }
    if (GW::Map::GetMapID() == native_map && GW::Map::GetIsMapLoaded()) {
        for (const auto id : restore) {
            if (const auto* agent = GW::Agents::GetAgentByID(id)) {
                GW::Agents::RefreshAgentNameTag(agent);
            }
        }
    }
    names.clear();
}
