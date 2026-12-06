#include "../core/Common.h"

#include <GWCA/Constants/QuestIDs.h>
#include <GWCA/Context/WorldContext.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/GameEntities/Quest.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/QuestMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Utilities/Hook.h>
#include <GWCA/Utilities/Hooker.h>
#include <GWCA/Utilities/Scanner.h>

#include "../core/EncString.h"
#include "../core/QuestGuard.h"
#include "../core/Fonts.h"
#include "../core/GameDat.h"
#include "../core/GameData.h"
#include "../core/Settings.h"
#include "../core/WorldMap.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "QuestTracker.h"

namespace {
    QuestTracker::Options options;
    QuestTracker::DistanceProvider distance_provider;

    constexpr uint32_t OBJECTIVE_FLAG_BULLET = 0x1;
    constexpr uint32_t OBJECTIVE_FLAG_COMPLETED = 0x2;
    constexpr uint32_t QUEST_MARKER_FILE_ID = 0x1b4d5;
    constexpr const char* completed_names[] = {"Show", "Dim", "Hide"};

    const char* ContinentName(const GW::Continent continent)
    {
        switch (continent) {
            case GW::Continent::Kryta: return "Tyria";
            case GW::Continent::Cantha: return "Cantha";
            case GW::Continent::BattleIsles: return "Battle Isles";
            case GW::Continent::Elona: return "Elona";
            case GW::Continent::RealmOfTorment: return "Realm of Torment";
            default: return "";
        }
    }

    GW::UI::UIInteractionCallback quest_log_callback = nullptr;
    GW::UI::UIInteractionCallback quest_log_original = nullptr;
    clock_t last_quest_click = 0;

    bool IsOutpost(const GW::AreaInfo* area)
    {
        if (!area) {
            return false;
        }
        switch (area->type) {
            case GW::RegionType::Outpost:
            case GW::RegionType::MissionOutpost:
            case GW::RegionType::City:
            case GW::RegionType::Marketplace:
            case GW::RegionType::HeroBattleOutpost:
            case GW::RegionType::Challenge:
                return true;
            default:
                return false;
        }
    }

    void TravelToClosest(const GW::Constants::MapID destination)
    {
        if (destination == GW::Constants::MapID::None) {
            return;
        }
        if (IsOutpost(GW::Map::GetMapInfo(destination))) {
            GW::Map::Travel(destination);
            return;
        }
        GW::Vec2f target;
        if (!WorldMap::MarkerPosition(destination, target)) {
            GW::Map::Travel(destination);
            return;
        }
        auto best = FLT_MAX;
        auto best_map = destination;
        for (uint32_t i = 1; i < static_cast<uint32_t>(GW::Constants::MapID::Count); i++) {
            const auto map = static_cast<GW::Constants::MapID>(i);
            const auto area = GW::Map::GetMapInfo(map);
            if (!IsOutpost(area)) {
                continue;
            }
            GW::Vec2f marker;
            if (!WorldMap::MarkerPosition(map, marker)) {
                continue;
            }
            const auto distance = (marker.x - target.x) * (marker.x - target.x) + (marker.y - target.y) * (marker.y - target.y);
            if (distance < best) {
                best = distance;
                best_map = map;
            }
        }
        GW::Map::Travel(best_map);
    }

    void __cdecl OnQuestLogRow(GW::UI::InteractionMessage* message, void* wparam, void* lparam)
    {
        GW::Hook::EnterHook();
        if (quest_log_original) {
            quest_log_original(message, wparam, lparam);
        }
        if (options.double_click_to_travel && message && message->message_id == GW::UI::UIMessage::kMouseClick2 && GW::Map::GetInstanceType() == GW::Constants::InstanceType::Outpost) {
            const auto packet = static_cast<GW::UI::UIPacket::kMouseAction*>(wparam);
            if (packet && packet->current_state == GW::UI::UIPacket::ActionState::MouseClick && (packet->child_offset_id & 0xffff0000) == 0x80000000) {
                const auto now = clock();
                if (last_quest_click != 0 && now - last_quest_click < 250) {
                    const auto quest_id = static_cast<GW::Constants::QuestID>(packet->child_offset_id & 0xffff);
                    if (const auto quest = GW::QuestMgr::GetQuest(quest_id)) {
                        TravelToClosest(quest->map_to);
                    }
                }
                last_quest_click = now;
            }
        }
        GW::Hook::LeaveHook();
    }

    struct Objective {
        Objective(const wchar_t* encoded, const bool is_completed)
            : text(encoded)
            , completed(is_completed)
        {
        }
        EncString text;
        bool completed;
    };

    GW::HookEntry hook_entry;
    GW::Constants::QuestID active_quest_id = GW::Constants::QuestID::None;
    EncString active_quest_name;
    GW::Constants::MapID active_quest_map = static_cast<GW::Constants::MapID>(0);
    std::vector<std::unique_ptr<Objective>> objectives;
    IDirect3DTexture9** quest_marker_texture = nullptr;
    bool force_update = false;

    void SetForceUpdate(GW::HookStatus*, GW::UI::UIMessage, void*, void*)
    {
        force_update = true;
    }

    // A quest's objectives arrive as one encoded string, one entry per objective
    void ParseQuestObjectives(const GW::Constants::QuestID quest_id)
    {
        objectives.clear();
        const auto quest = GW::QuestMgr::GetQuest(quest_id);
        if (!quest) {
            return;
        }
        if (!quest->objectives) {
            QuestGuard::RequestInfo(quest);
        }
        const wchar_t* current = quest->objectives;
        while (current) {
            const wchar_t* next = wcschr(current, 0x2);
            const auto length = next ? static_cast<size_t>(next - current) : wcslen(current);
            auto encoded = std::wstring(current, length);
            const auto content_start = encoded.find(0x10a);
            if (content_start == std::wstring::npos) {
                break;
            }
            encoded = encoded.substr(content_start + 1, encoded.size() - content_start - 2);
            objectives.push_back(std::make_unique<Objective>(encoded.c_str(), *current == 0x2af5));
            current = next ? next + 1 : nullptr;
        }
    }

    // Draws text, wrapped, in the current font with a soft shadow so it reads over any scenery
    void ShadowedText(ImDrawList* draw_list, const ImVec2& pos, const ImU32 color, const char* text, const float wrap_width)
    {
        const auto font = ImGui::GetFont();
        const auto size = ImGui::GetFontSize();
        draw_list->AddText(font, size, {pos.x + 1.f, pos.y + 1.f}, IM_COL32(0, 0, 0, 210), text, nullptr, wrap_width);
        draw_list->AddText(font, size, pos, color, text, nullptr, wrap_width);
    }

    ImVec2 MeasureWrapped(const char* text, const float wrap_width)
    {
        return ImGui::CalcTextSize(text, nullptr, false, wrap_width);
    }

    std::string FormatDistance(const float distance)
    {
        char text[32];
        if (distance >= 1000.f) {
            snprintf(text, sizeof(text), "%.1fk", distance / 1000.f);
        }
        else {
            snprintf(text, sizeof(text), "%.0f", distance);
        }
        return text;
    }
} // namespace

void QuestTracker::SetDistanceProvider(DistanceProvider provider)
{
    distance_provider = std::move(provider);
}

void QuestTracker::Init()
{
    Settings::Register("Quest Tracker", &options);
    quest_marker_texture = GameDat::Texture(QUEST_MARKER_FILE_ID);

    constexpr auto ui_messages = std::to_array({GW::UI::UIMessage::kQuestDetailsChanged, GW::UI::UIMessage::kQuestAdded, GW::UI::UIMessage::kClientActiveQuestChanged, GW::UI::UIMessage::kObjectiveComplete,
                                                GW::UI::UIMessage::kObjectiveAdd, GW::UI::UIMessage::kObjectiveUpdated});
    for (const auto message_id : ui_messages) {
        GW::UI::RegisterUIMessageCallback(&hook_entry, message_id, SetForceUpdate);
    }
    quest_log_callback = reinterpret_cast<GW::UI::UIInteractionCallback>(GW::Scanner::ToFunctionStart(GW::Scanner::FindAssertion("CtlFrameList.cpp", "selection", 0, 0), 0xfff));
    if (quest_log_callback) {
        GW::Hook::CreateHook(reinterpret_cast<void**>(&quest_log_callback), OnQuestLogRow, reinterpret_cast<void**>(&quest_log_original));
        GW::Hook::EnableHooks(quest_log_callback);
    }
    CompanionWindow::RegisterPage("Quest Tracker", ICON_FA_SCROLL, "A compact panel with your active quest and its objectives", [this] { DrawPage(); }, 12.f);
}

void QuestTracker::Shutdown()
{
    GW::UI::RemoveUIMessageCallback(&hook_entry);
    if (quest_log_callback) {
        GW::Hook::RemoveHook(quest_log_callback);
        quest_log_callback = nullptr;
        quest_log_original = nullptr;
    }
    objectives.clear();
}

void QuestTracker::Update(float)
{
    const auto quest_id = GW::QuestMgr::GetActiveQuestId();
    if (quest_id == active_quest_id && !force_update) {
        return;
    }
    force_update = false;
    active_quest_id = quest_id;
    active_quest_map = static_cast<GW::Constants::MapID>(0);

    if (const auto quest = GW::QuestMgr::GetQuest(quest_id)) {
        active_quest_name.reset(quest->name);
        ParseQuestObjectives(quest_id);
        active_quest_map = quest->map_to;
    }
    else if (static_cast<int32_t>(quest_id) == -1) {
        // Mission objectives
        const auto world_context = GW::GetWorldContext();
        const auto area_info = GW::Map::GetCurrentMapInfo();
        active_quest_name.reset(area_info && area_info->name_id ? area_info->name_id : 3);
        objectives.clear();
        for (const auto& objective : world_context->mission_objectives) {
            if (!objective.enc_str) {
                continue;
            }
            if (objective.type & OBJECTIVE_FLAG_BULLET) {
                objectives.push_back(std::make_unique<Objective>(objective.enc_str, (objective.type & OBJECTIVE_FLAG_COMPLETED) != 0));
            }
        }
    }
    else {
        active_quest_name.reset(1);
        objectives.clear();
    }
}

void QuestTracker::Draw(IDirect3DDevice9*)
{
    visible = options.visible;
    lock_move = options.lock_move;
    if (!visible) {
        return;
    }
    const bool has_quest = active_quest_id != GW::Constants::QuestID::None;
    if (!has_quest && options.hide_without_quest) {
        return;
    }

    const auto scale = GwUi::Scale();
    const auto text_scale = options.text_scale;
    const auto title_size = Fonts::Px(Fonts::Size::header2) * text_scale;
    const auto body_size = Fonts::Px(Fonts::Size::text) * text_scale * 0.95f;
    const auto width = options.width * scale;
    const auto pad = 10.f * scale;
    const auto marker_size = options.show_marker_icon ? 20.f * scale : 0.f;
    const auto bullet_column = 18.f * scale;
    const auto inner_width = width - pad * 2.f;

    const auto title = has_quest ? active_quest_name.string() : std::string("No active quest");
    std::string location;
    if (options.show_location && active_quest_map != static_cast<GW::Constants::MapID>(0)) {
        location = GameData::MapName(active_quest_map)->string();
        if (const auto info = GW::Map::GetMapInfo(active_quest_map)) {
            const auto* continent = ContinentName(info->continent);
            if (continent && *continent) {
                location += std::format(" ({})", continent);
            }
        }
    }

    size_t done = 0;
    std::vector<const Objective*> shown;
    for (const auto& objective : objectives) {
        if (objective->completed) {
            done++;
            if (options.completed_objectives == 2) {
                continue;
            }
        }
        shown.push_back(objective.get());
    }

    std::string distance;
    float distance_value = 0.f;
    if (options.show_distance && has_quest && distance_provider && distance_provider(distance_value) && distance_value > 0.f) {
        distance = FormatDistance(distance_value);
    }

    // Measure everything first so the panel can be sized to fit
    ImGui::PushFont(Fonts::Main(), title_size);
    const auto distance_width = distance.empty() ? 0.f : ImGui::CalcTextSize(distance.c_str()).x + 22.f * scale;
    const auto chevron_width = ImGui::CalcTextSize(ICON_FA_ANGLE_DOWN).x + 4.f * scale;
    const auto title_wrap = inner_width - marker_size - (marker_size > 0.f ? 6.f * scale : 0.f) - distance_width - chevron_width;
    const auto title_extent = MeasureWrapped(title.c_str(), title_wrap);
    ImGui::PopFont();

    ImGui::PushFont(Fonts::Main(), body_size);
    const auto location_extent = location.empty() ? ImVec2{0.f, 0.f} : MeasureWrapped(location.c_str(), inner_width - marker_size);
    std::vector<ImVec2> objective_extents;
    std::vector<std::string> objective_text;
    for (const auto objective : shown) {
        objective_text.push_back(const_cast<Objective*>(objective)->text.string());
        objective_extents.push_back(MeasureWrapped(objective_text.back().c_str(), inner_width - bullet_column));
    }
    ImGui::PopFont();

    const auto header_height = std::max(title_extent.y, marker_size);
    const auto progress_height = options.show_progress && !objectives.empty() ? 7.f * scale : 0.f;
    auto height = pad + header_height + (location.empty() ? 0.f : location_extent.y + 2.f * scale) + (progress_height > 0.f ? progress_height + 4.f * scale : 0.f);
    if (!options.collapsed) {
        for (const auto& extent : objective_extents) {
            height += extent.y + 6.f * scale;
        }
        if (!objective_extents.empty()) {
            height += 2.f * scale;
        }
    }
    height += pad;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, 0);
    ImGui::PushStyleColor(ImGuiCol_Border, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1.f, 1.f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::SetNextWindowPos({40.f, 220.f}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Quest Tracker", nullptr, WindowFlags(ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoNav))) {
        const auto origin = ImGui::GetCursorScreenPos();
        ImGui::Dummy({width, height});
        const auto draw_list = ImGui::GetWindowDrawList();
        const ImVec2 max{origin.x + width, origin.y + height};

        draw_list->AddRectFilled(origin, max, GwUi::WithAlpha(GwUi::kSidebar, options.background_opacity), 6.f);
        if (options.background_opacity > 0.05f) {
            draw_list->AddRect(origin, max, GwUi::WithAlpha(GwUi::kEdge, std::min(1.f, options.background_opacity + 0.2f)), 6.f);
        }
        draw_list->AddRectFilled({origin.x, origin.y + 8.f * scale}, {origin.x + 2.f * scale, max.y - 8.f * scale}, GwUi::WithAlpha(GwUi::kGold, 0.85f));

        auto y = origin.y + pad;
        const auto left = origin.x + pad;

        const ImVec2 header_min{origin.x, origin.y};
        const ImVec2 header_max{max.x, origin.y + pad + header_height};
        if (marker_size > 0.f && quest_marker_texture && *quest_marker_texture) {
            const auto uv1 = GwUi::UvCrop(*quest_marker_texture, {marker_size, marker_size});
            draw_list->AddImage(*quest_marker_texture, {left, y + (header_height - marker_size) / 2.f}, {left + marker_size, y + (header_height + marker_size) / 2.f}, {0.f, 0.f}, uv1);
        }
        ImGui::PushFont(Fonts::Main(), title_size);
        const auto title_x = left + marker_size + (marker_size > 0.f ? 6.f * scale : 0.f);
        ShadowedText(draw_list, {title_x, y + (header_height - title_extent.y) / 2.f}, GwUi::kGold, title.c_str(), title_wrap);
        const auto chevron = options.collapsed ? ICON_FA_ANGLE_DOWN : ICON_FA_ANGLE_UP;
        const auto chevron_size = ImGui::CalcTextSize(chevron);
        const auto chevron_x = max.x - pad - chevron_size.x;
        draw_list->AddText({chevron_x, y + (header_height - chevron_size.y) / 2.f}, GwUi::kMuted, chevron);
        if (!distance.empty()) {
            const auto size = ImGui::CalcTextSize(distance.c_str());
            const auto right = chevron_x - 8.f * scale;
            draw_list->AddText({right - size.x, y + (header_height - size.y) / 2.f}, GwUi::kCream, distance.c_str());
            const auto glyph_size = ImGui::CalcTextSize(ICON_FA_MAP_MARKER_ALT);
            draw_list->AddText({right - size.x - glyph_size.x - 4.f * scale, y + (header_height - glyph_size.y) / 2.f}, GwUi::kGoldDim, ICON_FA_MAP_MARKER_ALT);
        }
        ImGui::PopFont();
        y += header_height;

        if (!location.empty()) {
            ImGui::PushFont(Fonts::Main(), body_size);
            ShadowedText(draw_list, {left + marker_size + (marker_size > 0.f ? 6.f * scale : 0.f), y + 1.f * scale}, GwUi::kMuted, location.c_str(), inner_width - marker_size);
            ImGui::PopFont();
            y += location_extent.y + 2.f * scale;
        }

        if (progress_height > 0.f) {
            y += 3.f * scale;
            const ImVec2 bar_min{left, y + 1.f * scale};
            const ImVec2 bar_max{left + inner_width, y + 4.f * scale};
            draw_list->AddRectFilled(bar_min, bar_max, IM_COL32(0, 0, 0, 150), 2.f);
            const auto fraction = static_cast<float>(done) / static_cast<float>(objectives.size());
            if (fraction > 0.f) {
                draw_list->AddRectFilledMultiColor(bar_min, {bar_min.x + (bar_max.x - bar_min.x) * fraction, bar_max.y}, GwUi::kGold, GwUi::kGold, GwUi::kGoldDim, GwUi::kGoldDim);
            }
            draw_list->AddRect(bar_min, bar_max, GwUi::kEdgeSoft, 2.f);
            y += progress_height + 1.f * scale;
        }

        if (!options.collapsed && !shown.empty()) {
            y += 2.f * scale;
            ImGui::PushFont(Fonts::Main(), body_size);
            for (size_t i = 0; i < shown.size(); i++) {
                const bool completed = shown[i]->completed;
                const bool dim = completed && options.completed_objectives == 1;
                const auto line_height = ImGui::GetTextLineHeight();
                const ImVec2 centre{left + 5.f * scale, y + line_height / 2.f};
                if (completed) {
                    draw_list->AddCircleFilled(centre, 5.f * scale, GwUi::WithAlpha(GwUi::kGold, dim ? 0.55f : 1.f));
                    const auto tick = ImGui::CalcTextSize(ICON_FA_CHECK);
                    draw_list->AddText(ImGui::GetFont(), body_size * 0.55f, {centre.x - tick.x * 0.275f, centre.y - tick.y * 0.275f}, IM_COL32(24, 18, 10, 255), ICON_FA_CHECK);
                }
                else {
                    draw_list->AddCircleFilled(centre, 5.f * scale, IM_COL32(0, 0, 0, 120));
                    draw_list->AddCircle(centre, 5.f * scale, GwUi::kGold, 0, 1.6f);
                    draw_list->AddCircleFilled(centre, 2.f * scale, GwUi::WithAlpha(GwUi::kGold, 0.8f));
                }
                ShadowedText(draw_list, {left + bullet_column, y}, dim ? GwUi::kMuted : GwUi::kCream, objective_text[i].c_str(), inner_width - bullet_column);
                y += objective_extents[i].y + 6.f * scale;
            }
            ImGui::PopFont();
        }

        // Click the panel's top to fold it up or down (a drag moves the window instead)
        const bool header_hovered = ImGui::IsMouseHoveringRect(header_min, header_max) && ImGui::IsWindowHovered();
        if (header_hovered) {
            ImGui::SetTooltip(options.collapsed ? "Click to show the objectives" : "Click to fold the objectives away");
            if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && ImGui::GetIO().MouseDragMaxDistanceSqr[0] < 25.f) {
                options.collapsed = !options.collapsed;
            }
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
}

void QuestTracker::DrawPage()
{
    using namespace GwUi;

    BeginCard("Quest tracker", ICON_FA_SCROLL);
    Toggle("Show quest tracker", &options.visible);
    Toggle("Lock position", &options.lock_move, "Drag the panel to move it. Click its title to fold the objectives away.");
    Toggle("Hide when there is no active quest", &options.hide_without_quest);
    Toggle("Folded", &options.collapsed, "Only the title and progress, no objectives.");
    EndCard();

    BeginCard("What it shows", ICON_FA_EYE);
    Toggle("Quest marker icon", &options.show_marker_icon);
    Toggle("Where the quest is", &options.show_location, "The map and continent the quest leads to, under the title.");
    Toggle("Double-click a quest to travel", &options.double_click_to_travel, "In an outpost, double-click a quest log entry to travel to the closest outpost.");
    Toggle("Progress bar", &options.show_progress, "How many of the objectives are done.");
    Toggle("Distance to the quest marker", &options.show_distance, "Shown beside the title once GW Companion has worked out a route to the marker on this map.");
    Choice("Completed objectives", &options.completed_objectives, completed_names, 3);
    EndCard();

    BeginCard("Look", ICON_FA_PALETTE);
    SliderFloat("Width", &options.width, 180.f, 600.f, "%.0f px");
    SliderFloat("Text size", &options.text_scale, 0.7f, 1.8f, "%.2f");
    SliderFloat("Panel opacity", &options.background_opacity, 0.f, 1.f, "%.2f", "0 leaves only the text, with a soft shadow.");
    EndCard();
}
