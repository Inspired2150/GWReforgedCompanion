#include "../core/Common.h"
#include "../ui/TextSizes.h"
#include "../ui/HudLayout.h"
#include "../core/GwTooltip.h"

#include <GWCA/Constants/QuestIDs.h>
#include <GWCA/Context/WorldContext.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Camera.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/GameEntities/Quest.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/CameraMgr.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/ItemMgr.h>
#include <GWCA/Managers/QuestMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Utilities/Hook.h>
#include <GWCA/Utilities/Hooker.h>
#include <GWCA/Utilities/Scanner.h>

#include "../core/EncString.h"
#include "../core/QuestGuard.h"
#include "../core/QuestHints.h"
#include "../core/QuestMarkers.h"
#include "../core/Fonts.h"
#include "../core/GameText.h"
#include "../core/GameData.h"
#include "../core/ItemTracking.h"
#include "../core/Log.h"
#include "../core/Settings.h"
#include "../core/Textures.h"
#include "../core/WorldMap.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "InventoryWindow.h"
#include "ItemTools.h"
#include "QuestTracker.h"

namespace {
    QuestTracker::Options options;
    QuestTracker::DistanceProvider distance_provider;
    QuestTracker::HeadingProvider heading_provider;

    constexpr uint32_t OBJECTIVE_FLAG_COMPLETED = 0x2;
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
                        QuestTracker::TravelTo(quest->map_to);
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
    bool force_update = false;

    void SetForceUpdate(GW::HookStatus*, GW::UI::UIMessage, void*, void*)
    {
        force_update = true;
    }

    std::vector<std::unique_ptr<Objective>> ParseObjectives(const wchar_t* text)
    {
        std::vector<std::unique_ptr<Objective>> parsed;
        for (const auto& objective : GameText::Objectives(text)) {
            parsed.push_back(std::make_unique<Objective>(objective.encoded.c_str(), objective.done));
        }
        return parsed;
    }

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
        objectives = ParseObjectives(quest->objectives);
    }

    // What is left to do on the story quest shown under the active one. Its details are asked for once a second until
    // they arrive, and read again only when they change.
    GW::Constants::QuestID story_objectives_id = GW::Constants::QuestID::None;
    std::wstring story_objectives_raw;
    std::vector<std::unique_ptr<Objective>> story_objectives;

    void RefreshStoryObjectives(const GW::Quest* quest)
    {
        if (!quest) {
            story_objectives.clear();
            story_objectives_raw.clear();
            story_objectives_id = GW::Constants::QuestID::None;
            return;
        }
        if (quest->quest_id != story_objectives_id) {
            story_objectives.clear();
            story_objectives_raw.clear();
            story_objectives_id = quest->quest_id;
        }
        if (!quest->objectives) {
            static ULONGLONG last_request = 0;
            const auto now = GetTickCount64();
            if (now - last_request > 1000) {
                last_request = now;
                QuestGuard::RequestInfo(quest);
            }
            return;
        }
        if (story_objectives_raw != quest->objectives) {
            story_objectives_raw = quest->objectives;
            story_objectives = ParseObjectives(quest->objectives);
        }
    }

    // In a mission, and wherever else the game sets objectives for the area, those lead the tracker in place of your quest.
    // Read again only when they change.
    std::vector<std::unique_ptr<Objective>> mission_objectives;
    EncString mission_name;

    bool RefreshMissionObjectives()
    {
        static std::wstring last;
        static GW::Constants::MapID last_map{};
        std::wstring now;
        const auto world = GW::GetWorldContext();
        if (world && GW::Map::GetInstanceType() == GW::Constants::InstanceType::Explorable) {
            for (const auto& objective : world->mission_objectives) {
                if (objective.enc_str && *objective.enc_str) {
                    now += (objective.type & OBJECTIVE_FLAG_COMPLETED) ? L'+' : L'-';
                    now += objective.enc_str;
                    now += L'\n';
                }
            }
        }
        const auto map = GW::Map::GetMapID();
        if (now == last && map == last_map) {
            return !mission_objectives.empty();
        }
        last = now;
        last_map = map;
        mission_objectives.clear();
        if (!now.empty()) {
            for (const auto& objective : world->mission_objectives) {
                if (objective.enc_str && *objective.enc_str) {
                    mission_objectives.push_back(std::make_unique<Objective>(objective.enc_str, (objective.type & OBJECTIVE_FLAG_COMPLETED) != 0));
                }
            }
            const auto area = GW::Map::GetCurrentMapInfo();
            mission_name.reset(area && area->name_id ? area->name_id : 3);
            Log::Log("quest tracker: %zu mission objectives on map %u", mission_objectives.size(), static_cast<unsigned>(map));
        }
        return !mission_objectives.empty();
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

    constexpr ImU32 STORY_COLOR = IM_COL32(88, 205, 68, 255);
    constexpr ImU32 EVENT_COLOR = IM_COL32(242, 166, 36, 255);
    constexpr ImU32 TEXT_COLOR = IM_COL32(255, 255, 255, 255);
    constexpr ImU32 SOFT_COLOR = IM_COL32(228, 228, 228, 255);
    constexpr ImU32 DONE_COLOR = IM_COL32(165, 170, 165, 255);

    // Where everything goes, measured from Guild Wars 2 at 1080p
    constexpr float COLUMN = 330.f;      // how wide the tracker is
    constexpr float TEXT_LEFT = 70.f;    // where the titles start
    constexpr float INDENT = 94.f;       // where the lines under the description start
    constexpr float RIGHT_MARGIN = 9.f;
    constexpr float ICON_MIDDLE = 49.f;  // the middle of the small icons
    const float& TITLE = TextSizes::questTitle;       // font sizes
    const float& LINE = TextSizes::questLine;
    const float& SMALL = TextSizes::questSmall;
    constexpr int AREA_LINES = 3;        // quests listed before "More"

    bool area_expanded = false;
    std::map<uint32_t, std::pair<std::wstring, std::unique_ptr<EncString>>> quest_names;

    const std::string& QuestName(const GW::Quest& quest)
    {
        auto& entry = quest_names[static_cast<uint32_t>(quest.quest_id)];
        if (!entry.second || entry.first != quest.name) {
            entry.first = quest.name;
            entry.second = std::make_unique<EncString>(quest.name);
        }
        return entry.second->string();
    }

    void MakeActive(const GW::Constants::QuestID quest_id)
    {
        GW::GameThread::Enqueue([quest_id] { GW::QuestMgr::SetActiveQuestId(quest_id); });
    }

    struct Painter {
        ImDrawList* draw_list;
        ImVec2 origin;
        float scale;

        [[nodiscard]] ImVec2 At(const float x, const float y) const { return {origin.x + x * scale, origin.y + y * scale}; }

        [[nodiscard]] ImVec2 Measure(ImFont* font, const float size, const std::string& text, const float wrap = 0.f) const
        {
            const auto extent = font->CalcTextSizeA(size * scale, FLT_MAX, wrap * scale, text.c_str());
            return {extent.x / scale, extent.y / scale};
        }

        // Text with a dark edge, so that it reads over sky and snow alike. Returns its height.
        float Text(ImFont* font, const float size, const float x, const float y, const ImU32 color, const std::string& text, const float wrap = 0.f) const
        {
            const auto at = At(x, y);
            const auto edge = std::max(1.f, std::floor(scale));
            for (const auto& offset : {ImVec2(-1.f, 0.f), ImVec2(1.f, 0.f), ImVec2(0.f, -1.f), ImVec2(0.f, 1.f), ImVec2(1.f, 1.f)}) {
                draw_list->AddText(font, size * scale, {at.x + offset.x * edge, at.y + offset.y * edge}, IM_COL32(0, 0, 0, 120), text.c_str(), nullptr, wrap * scale);
            }
            draw_list->AddText(font, size * scale, at, color, text.c_str(), nullptr, wrap * scale);
            return Measure(font, size, text, wrap).y;
        }

        void Icon(const char* name, const float x, const float y, const float width, const float height) const
        {
            Image(std::format("gw2/quest/{}.png", name), x, y, width, height);
        }

        void Image(const std::string& asset, const float x, const float y, const float width, const float height) const
        {
            const auto texture = Textures::FromAsset(asset);
            if (texture && *texture) {
                draw_list->AddImage(*texture, At(x, y), At(x + width, y + height));
            }
        }

        // The story marker: an inked disc with the green swirl, and an arrowhead that circles it to point `towards` (a direction on screen)
        void Pin(const ImVec2& towards) const
        {
            constexpr float x = 36.f, y = 42.f;  // the middle of the disc
            constexpr float disc = 46.8f;        // the art's size; its solid circle is 41.5 across
            Icon("pin_disc", x - disc * 0.496f, y - disc * 0.508f, disc, disc);
            draw_list->AddCircleFilled(At(x, y), 19.5f * scale, IM_COL32(46, 44, 42, 120), 48); // charcoal rather than black
            draw_list->AddCircle(At(x, y), 20.f * scale, IM_COL32(170, 150, 120, 80), 48, std::max(1.f, scale));
            Image("gw2/map/quest.png", x - 12.5f, y - 12.5f, 25.f, 25.f);

            const auto arrow = Textures::FromAsset("gw2/quest/pin_arrow.png");
            if (!arrow || !*arrow) {
                return;
            }
            constexpr float wide = 41.f, tall = 48.f, reach = 27.f;
            const ImVec2 side{-towards.y, towards.x};
            const auto corner = [&](const float u, const float v) {
                const auto across = (u - 0.516f) * wide;
                const auto ahead = (0.508f - v) * tall;
                return At(x + towards.x * (reach + ahead) + side.x * across, y + towards.y * (reach + ahead) + side.y * across);
            };
            draw_list->AddImageQuad(*arrow, corner(0.f, 0.f), corner(1.f, 0.f), corner(1.f, 1.f), corner(0.f, 1.f));
        }

        // The thin line between two entries, fading in from the left
        void Separator(const float y) const
        {
            const auto top = std::floor(At(0.f, y).y);
            const auto bottom = top + std::max(1.f, std::floor(scale));
            constexpr ImU32 clear = IM_COL32(255, 255, 255, 0);
            constexpr ImU32 line = IM_COL32(255, 255, 255, 62);
            draw_list->AddRectFilledMultiColor({At(TEXT_LEFT - 10.f, 0.f).x, top}, {At(TEXT_LEFT + 50.f, 0.f).x, bottom}, clear, line, line, clear);
            draw_list->AddRectFilled({At(TEXT_LEFT + 50.f, 0.f).x, top}, {At(COLUMN, 0.f).x, bottom}, line);
        }

        // True when clicked (a drag moves the tracker instead)
        [[nodiscard]] bool Row(const float y, const float height, const char* tooltip, bool& hovered) const
        {
            hovered = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(At(0.f, y), At(COLUMN, y + height));
            if (!hovered) {
                return false;
            }
            if (tooltip && *tooltip) {
                GwTooltip::Tip("%s", tooltip);
            }
            return ImGui::IsMouseReleased(ImGuiMouseButton_Left) && ImGui::GetIO().MouseDragMaxDistanceSqr[0] < 25.f;
        }

        // A line through each line of a text drawn at x, y with this wrap: a finished step
        void Strike(ImFont* font, const float size, const float x, const float y, const ImU32 color, const std::string& text, const float wrap) const
        {
            const char* line = text.c_str();
            const char* end = line + text.size();
            float line_y = y;
            while (line < end) {
                const char* stop = wrap > 0.f ? font->CalcWordWrapPosition(size * scale, line, end, wrap * scale) : end;
                if (stop <= line) {
                    stop = end;
                }
                const char* shown_end = stop;
                while (shown_end > line && (shown_end[-1] == ' ' || shown_end[-1] == '\n')) {
                    shown_end--;
                }
                const auto width = font->CalcTextSizeA(size * scale, FLT_MAX, 0.f, line, shown_end).x / scale;
                const auto from = At(x, line_y + size * 0.56f);
                draw_list->AddLine(from, {from.x + width * scale, from.y}, color, std::max(1.f, std::floor(scale)));
                line_y += size * 1.0f;
                line = stop;
                while (line < end && (*line == ' ' || *line == '\n')) {
                    line++;
                }
            }
        }

        // Cuts a name short with dots when it does not fit on its line
        [[nodiscard]] std::string Fit(ImFont* font, const float size, std::string text, const float width) const
        {
            if (Measure(font, size, text).x <= width) {
                return text;
            }
            while (!text.empty() && Measure(font, size, text + "...").x > width) {
                do {
                    text.pop_back();
                } while (!text.empty() && (static_cast<unsigned char>(text.back()) & 0xC0) == 0x80);
            }
            return text + "...";
        }
    };

    std::string Lower(std::string text)
    {
        std::ranges::transform(text, text.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }

    std::string WithCommas(uint32_t value)
    {
        auto digits = std::to_string(value);
        for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3) {
            digits.insert(static_cast<size_t>(at), ",");
        }
        return digits;
    }

    // "Accumulate 10,000 unspent Luxon faction points": which faction, how many are asked for, and how many there are
    struct FactionGoal {
        const char* name = "";
        uint32_t have = 0;
        uint32_t need = 0;
        ImU32 color = 0;
    };

    bool FactionGoalOf(const std::string& text, FactionGoal& goal)
    {
        const auto lower = Lower(text);
        if (lower.find("faction") == std::string::npos) {
            return false;
        }
        const auto world = GW::GetWorldContext();
        if (!world) {
            return false;
        }
        const bool unspent = lower.find("unspent") != std::string::npos;
        const bool total = !unspent && (lower.find("earn") != std::string::npos || lower.find("total") != std::string::npos);
        if (lower.find("luxon") != std::string::npos) {
            goal.name = "Luxon";
            goal.have = total ? world->total_earned_luxon : world->current_luxon;
            goal.color = IM_COL32(104, 170, 255, 255);
        }
        else if (lower.find("kurzick") != std::string::npos) {
            goal.name = "Kurzick";
            goal.have = total ? world->total_earned_kurzick : world->current_kurzick;
            goal.color = IM_COL32(226, 96, 92, 255);
        }
        else if (lower.find("imperial") != std::string::npos) {
            goal.name = "Imperial";
            goal.have = total ? world->total_earned_imperial : world->current_imperial;
            goal.color = IM_COL32(222, 186, 70, 255);
        }
        else if (lower.find("balthazar") != std::string::npos) {
            goal.name = "Balthazar";
            goal.have = total ? world->total_earned_balth : world->current_balth;
            goal.color = IM_COL32(176, 128, 224, 255);
        }
        else {
            return false;
        }
        // the first number of a hundred or more, with or without commas
        uint32_t number = 0;
        bool in_number = false;
        for (const char c : lower + " ") {
            if (c >= '0' && c <= '9') {
                number = number * 10 + static_cast<uint32_t>(c - '0');
                in_number = true;
            }
            else if (c == ',' && in_number) {
                continue;
            }
            else {
                if (in_number && number >= 100) {
                    goal.need = number;
                    return true;
                }
                number = 0;
                in_number = false;
            }
        }
        return false;
    }

    // The reward and the story of a quest, as the quest log gives them
    std::map<uint32_t, std::pair<std::wstring, std::unique_ptr<EncString>>> quest_texts;

    const std::string& QuestText(const GW::Quest& quest)
    {
        static const std::string none;
        if (!quest.description) {
            return none;
        }
        auto& entry = quest_texts[static_cast<uint32_t>(quest.quest_id)];
        if (!entry.second || entry.first != quest.description) {
            entry.first = quest.description;
            entry.second = std::make_unique<EncString>(quest.description);
        }
        return entry.second->string();
    }

    // A tooltip with a wrapped body
    void WrappedTooltip(const std::string& heading, const std::string& body)
    {
        GwTooltip::Begin();
        if (!heading.empty()) {
            ImGui::TextUnformatted(heading.c_str());
        }
        if (!body.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(205, 205, 205, 255));
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.f);
            ImGui::TextUnformatted(body.c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
        }
        GwTooltip::End();
    }

    struct Nearby {
        GW::Constants::QuestID quest_id;
        std::string name;
        float distance; // negative when the quest has no marker
    };

    // The objectives of a quest in the order its log gives them: what is left in italics, what is done greyed and struck through. A goal of
    // faction points shows how many there are against how many are asked for. Pointing at one tells more; clicking one of the story quest's
    // makes that quest the active one. Returns the height reached.
    float DrawObjectives(const Painter& paint, ImFont* font, ImFont* italic, const std::vector<std::unique_ptr<Objective>>& list, float y, const float left, const float right, const float open_size, const float done_size, const GW::Quest* quest,
                         const bool click_activates)
    {
        const auto wrap = right - left;
        for (const auto& objective : list) {
            const auto& text = objective->text.string();
            if (text.empty() || (objective->completed && options.completed_objectives == 2)) {
                continue;
            }
            const bool done = objective->completed;
            FactionGoal goal;
            const bool faction = !done && FactionGoalOf(text, goal);
            const auto size = done ? done_size : open_size;
            ImFont* const used = done ? font : italic;
            const auto height = paint.Measure(used, size, text, wrap).y;
            const auto bar_room = faction ? 15.f : 0.f;
            const auto row = height + bar_room + 3.f;
            bool hovered = false;
            const bool clicked = paint.Row(y, row, nullptr, hovered);
            if (hovered) {
                paint.draw_list->AddRectFilled(paint.At(left - 8.f, y - 1.f), paint.At(COLUMN - 4.f, y + row - 1.f), IM_COL32(255, 255, 255, 16));
            }
            const auto color = done ? (options.completed_objectives == 1 ? DONE_COLOR : SOFT_COLOR) : TEXT_COLOR;
            paint.Text(used, size, left, y, color, text, wrap);
            if (done) {
                paint.Strike(used, size, left, y, color, text, wrap);
            }
            if (faction) {
                const auto fraction = std::clamp(static_cast<float>(goal.have) / static_cast<float>(std::max(goal.need, 1u)), 0.f, 1.f);
                const bool reached = goal.have >= goal.need;
                const auto bar_width = std::min(wrap - 112.f, 150.f);
                const auto top = y + height + 3.f;
                paint.draw_list->AddRectFilled(paint.At(left, top), paint.At(left + bar_width, top + 7.f), IM_COL32(0, 0, 0, 170));
                paint.draw_list->AddRectFilled(paint.At(left + 1.f, top + 1.f), paint.At(left + 1.f + (bar_width - 2.f) * fraction, top + 6.f), reached ? STORY_COLOR : goal.color);
                paint.draw_list->AddRect(paint.At(left, top), paint.At(left + bar_width, top + 7.f), IM_COL32(255, 255, 255, 90));
                paint.Text(font, SMALL, left + bar_width + 7.f, top - 4.f, reached ? STORY_COLOR : SOFT_COLOR, WithCommas(goal.have) + " / " + WithCommas(goal.need));
            }
            if (hovered) {
                if (faction) {
                    const bool reached = goal.have >= goal.need;
                    WrappedTooltip(std::format("{} faction", goal.name), reached ? std::format("You have {} of the {} asked for. This is done: see who gave you the quest.", WithCommas(goal.have), WithCommas(goal.need))
                                                                                  : std::format("You have {} of the {} asked for: {} to go.", WithCommas(goal.have), WithCommas(goal.need), WithCommas(goal.need - goal.have)));
                }
                else if (quest) {
                    auto body = QuestText(*quest);
                    if (body.size() > 700) {
                        body.resize(700);
                        body += "...";
                    }
                    WrappedTooltip(QuestName(*quest), body);
                }
            }
            if (clicked && click_activates && quest) {
                MakeActive(quest->quest_id);
            }
            y += row;
        }
        return y;
    }
} // namespace

void QuestTracker::SetDistanceProvider(DistanceProvider provider)
{
    distance_provider = std::move(provider);
}

void QuestTracker::SetHeadingProvider(HeadingProvider provider)
{
    heading_provider = std::move(provider);
}

void QuestTracker::TravelTo(const GW::Constants::MapID destination)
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

bool QuestTracker::DoubleClickTravels() { return options.double_click_to_travel; }

void QuestTracker::Init()
{
    Settings::Register("Quest Tracker", &options);
    ItemTracking::Init();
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
    CompanionWindow::RegisterPage("Quest Tracker", ICON_FA_SCROLL, "Your quests in the top right corner", [this] { DrawPage(); }, 12.f);
}

void QuestTracker::Shutdown()
{
    QuestMarkers::Save();
    GW::UI::RemoveUIMessageCallback(&hook_entry);
    if (quest_log_callback) {
        GW::Hook::RemoveHook(quest_log_callback);
        quest_log_callback = nullptr;
        quest_log_original = nullptr;
    }
    objectives.clear();
    mission_objectives.clear();
    quest_names.clear();
}

std::string QuestTracker::ActiveObjectiveText()
{
    std::string text;
    for (const auto& objective : objectives) {
        if (!objective->completed) {
            text += objective->text.string();
            text += '\n';
        }
    }
    return text;
}

void QuestTracker::Update(float)
{
    QuestMarkers::Update();
    const auto quest_id = QuestGuard::ActiveQuestId();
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
            objectives.push_back(std::make_unique<Objective>(objective.enc_str, (objective.type & OBJECTIVE_FLAG_COMPLETED) != 0));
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
    if (!visible || GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        return;
    }
    const auto player = GW::Agents::GetControlledCharacter();
    if (!player) {
        return;
    }
    const auto map_id = GW::Map::GetMapID();
    static int listing_tries = 0;
    if (listing_tries >= 0 && listing_tries++ < 900) {
        if (const auto log = GW::QuestMgr::GetQuestLog()) {
            bool ready = log->size() > 0;
            for (auto& quest : *log) {
                ready = ready && quest.name && !QuestName(quest).empty();
            }
            if (ready) {
                listing_tries = -1;
                for (auto& quest : *log) {
                    Log::Log("quest log: id %u state 0x%X primary %d regional %d done %d from %u to %u: %s", static_cast<unsigned>(quest.quest_id), quest.log_state, quest.IsPrimary(), quest.IsAreaPrimary(), quest.IsCompleted(),
                             static_cast<unsigned>(quest.map_from), static_cast<unsigned>(quest.map_to), QuestName(quest).c_str());
                }
            }
        }
    }
    const bool has_quest = active_quest_id != GW::Constants::QuestID::None;
    const auto active = has_quest ? GW::QuestMgr::GetQuest(active_quest_id) : nullptr;
    const bool on_mission = RefreshMissionObjectives();
    const auto leading_id = on_mission ? GW::Constants::QuestID::None : active_quest_id;
    const auto distance_to = [player](const GW::Quest& quest) {
        return std::isfinite(quest.marker.x) && std::isfinite(quest.marker.y) ? std::hypot(quest.marker.x - player->pos.x, quest.marker.y - player->pos.y) : -1.f;
    };

    // your story quest, and everything else that can be done on this map
    const GW::Quest* story = nullptr;
    std::vector<Nearby> nearby;
    if (const auto log = GW::QuestMgr::GetQuestLog()) {
        if (options.show_story) {
            // the closest story quest, from the main quests and those of each region: unfinished before finished, then on this map, then fewest maps to travel through
            static GW::Constants::MapID hops_from{};
            static std::map<uint32_t, int> hops;
            if (hops_from != map_id) {
                hops_from = map_id;
                hops.clear();
            }
            // The game only says where a quest leads to for the one that is active (the others point at a map that is not on
            // the world map), so for those it is the map the quest was given on.
            const auto maps_away = [map_id](const GW::Quest& quest) {
                const auto found = hops.find(static_cast<uint32_t>(quest.quest_id));
                if (found != hops.end()) {
                    return found->second;
                }
                GW::Vec2f unused;
                const auto target = WorldMap::MarkerPosition(quest.map_to, unused) ? quest.map_to : quest.map_from;
                int count = 1000;
                if (target == map_id) {
                    count = 0;
                }
                else if (const auto path = WorldMap::FindMapPath(map_id, target); !path.empty()) {
                    count = static_cast<int>(path.size()) - 1;
                }
                hops[static_cast<uint32_t>(quest.quest_id)] = count;
                static std::set<uint64_t> reported;
                if (reported.insert((static_cast<uint64_t>(map_id) << 32) | static_cast<uint32_t>(quest.quest_id)).second) {
                    Log::Log("story quest %u: given on map %u, leads to %u, %d maps away from map %u", static_cast<unsigned>(quest.quest_id), static_cast<unsigned>(quest.map_from), static_cast<unsigned>(quest.map_to), count, static_cast<unsigned>(map_id));
                }
                return count;
            };
            for (auto& quest : *log) {
                // the log's "Primary ..." groups: your main quests, and the main quests of each region, such as "Primary Norn Quests"
                if (!quest.name || quest.quest_id == leading_id || !(quest.IsPrimary() || quest.IsAreaPrimary())) {
                    continue;
                }
                if (!story) {
                    story = &quest;
                    continue;
                }
                const auto current = const_cast<GW::Quest*>(story);
                const auto key = [&](GW::Quest& candidate) {
                    const auto away = maps_away(candidate);
                    return std::tuple{candidate.IsCompleted(), away, away == 0 ? std::max(0.f, distance_to(candidate)) : 0.f};
                };
                if (key(quest) < key(*current)) {
                    story = &quest;
                }
            }
        }
        if (options.show_area_quests) {
            for (auto& quest : *log) {
                if (!quest.name || quest.quest_id == leading_id || (story && quest.quest_id == story->quest_id) || quest.map_to != map_id) {
                    continue;
                }
                nearby.push_back({quest.quest_id, QuestName(quest), distance_to(quest)});
            }
        }
    }
    std::ranges::stable_sort(nearby, [](const Nearby& a, const Nearby& b) {
        return (a.distance < 0.f ? FLT_MAX : a.distance) < (b.distance < 0.f ? FLT_MAX : b.distance);
    });
    RefreshStoryObjectives(options.story_objectives ? story : nullptr);
    // the active quest's objectives arrive when the game is asked for them, and change as the quest goes on
    if (active) {
        static GW::Constants::QuestID refreshed_for = GW::Constants::QuestID::None;
        static std::wstring raw;
        static ULONGLONG last_request = 0;
        if (refreshed_for != active->quest_id) {
            refreshed_for = active->quest_id;
            raw.clear();
        }
        if (!active->objectives) {
            const auto now = GetTickCount64();
            if (now - last_request > 1000) {
                last_request = now;
                QuestGuard::RequestInfo(active);
            }
        }
        else if (raw != active->objectives) {
            raw = active->objectives;
            objectives = ParseObjectives(active->objectives);
        }
    }
    const auto tracked = options.show_tracked ? ItemTracking::All() : std::vector<ItemTracking::Entry>{};
    if (!has_quest && !on_mission && !story && nearby.empty() && tracked.empty()) {
        return;
    }

    const auto display = ImGui::GetIO().DisplaySize;
    const auto scale = HudLayout::Scale(display.y) * options.size;
    if (options.docked) {
        ImGui::SetNextWindowPos({display.x - std::floor(COLUMN * scale), std::floor(options.top * scale)}, ImGuiCond_Always);
    }
    else {
        ImGui::SetNextWindowPos({display.x - std::floor(COLUMN * scale), 0.f}, ImGuiCond_FirstUseEver);
    }
    ImGui::PushStyleColor(ImGuiCol_WindowBg, 0);
    ImGui::PushStyleColor(ImGuiCol_Border, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.f, 0.f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {1.f, 1.f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    auto flags = WindowFlags(ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoNav);
    if (options.docked) {
        flags |= ImGuiWindowFlags_NoMove;
    }
    if (ImGui::Begin("Quest Tracker", nullptr, flags)) {
        const Painter paint{ImGui::GetWindowDrawList(), ImGui::GetCursorScreenPos(), scale};
        const auto font = Fonts::Quest();
        const auto italic = Fonts::QuestItalic();
        const auto right = COLUMN - RIGHT_MARGIN;
        const auto wrap = right - TEXT_LEFT;

        if (options.shade > 0.f) {
            const auto height = ImGui::GetWindowHeight();
            const auto dark = IM_COL32(0, 0, 0, static_cast<int>(options.shade * 255.f));
            paint.draw_list->AddRectFilledMultiColor(paint.At(0.f, 0.f), {paint.At(COLUMN, 0.f).x, paint.origin.y + height}, IM_COL32(0, 0, 0, 0), dark, dark, IM_COL32(0, 0, 0, 0));
        }

        float y = 0.f;
        bool hovered = false;

        // ---- the mission you are in, or else the quest you are on: the story marker, its name, what to do ----
        const auto led = on_mission ? nullptr : active;
        const auto goes_to = on_mission ? static_cast<GW::Constants::MapID>(0) : active_quest_map;
        const auto& steps = on_mission ? mission_objectives : objectives;
        if (has_quest || on_mission) {
            // the arrow turns with the camera towards the way to your quest, and rests pointing down without one
            ImVec2 towards{0.f, 1.f};
            if (options.arrow_points && !on_mission) {
                float x = 0.f, y_world = 0.f;
                bool known = heading_provider && heading_provider(x, y_world);
                if (!known && active && std::isfinite(active->marker.x) && std::isfinite(active->marker.y)) {
                    x = active->marker.x;
                    y_world = active->marker.y;
                    known = true;
                }
                const auto camera = GW::CameraMgr::GetCamera();
                const auto dx = x - player->pos.x;
                const auto dy = y_world - player->pos.y;
                const auto length = std::hypot(dx, dy);
                if (known && camera && length > 1.f) {
                    const auto yaw = camera->GetCurrentYaw();
                    const auto forward_x = std::cos(yaw), forward_y = std::sin(yaw);
                    towards = {(dx * forward_y - dy * forward_x) / length, -(dx * forward_x + dy * forward_y) / length};
                }
            }
            paint.Pin(towards);

            std::string distance;
            if (options.show_distance && !on_mission) {
                float value = 0.f;
                if (!(distance_provider && distance_provider(value) && value > 0.f)) {
                    value = active && active->map_to == map_id ? distance_to(*active) : -1.f;
                }
                if (value > 0.f) {
                    distance = std::format("({})", FormatDistance(value));
                }
            }
            const auto distance_width = distance.empty() ? 0.f : paint.Measure(font, TITLE, distance).x;
            const auto title = on_mission ? mission_name.string() : active_quest_name.string();
            const auto title_wrap = wrap - (distance.empty() ? 0.f : distance_width + 8.f);
            const auto title_height = std::max(TITLE, paint.Measure(font, TITLE, title, title_wrap).y);
            if (paint.Row(0.f, 5.f + title_height, nullptr, hovered)) {
                options.collapsed = !options.collapsed;
            }
            if (hovered) {
                auto body = led ? QuestText(*led) : std::string();
                if (body.size() > 700) {
                    body.resize(700);
                    body += "...";
                }
                WrappedTooltip(title, std::string(options.collapsed ? "Click to show the objectives." : "Click to fold the objectives away.") + (body.empty() ? "" : "\n\n" + body));
            }
            paint.Text(font, TITLE, TEXT_LEFT, 5.f, STORY_COLOR, title, title_wrap);
            if (!distance.empty()) {
                paint.Text(font, TITLE, right - distance_width, 5.f, SOFT_COLOR, distance);
            }
            y = 5.f + title_height + 5.f;

            std::string where;
            if (options.show_location && goes_to != static_cast<GW::Constants::MapID>(0) && goes_to != map_id) {
                where = GameData::MapName(goes_to)->string();
                const auto info = GW::Map::GetMapInfo(goes_to);
                const auto here = GW::Map::GetCurrentMapInfo();
                if (!where.empty() && info && here && info->continent != here->continent && *ContinentName(info->continent)) {
                    where += std::format(" ({})", ContinentName(info->continent));
                }
            }
            // a place that is shut, and how it is opened, which the game does not say
            const auto goal_name = goes_to != static_cast<GW::Constants::MapID>(0) ? GameData::MapName(goes_to)->string() : std::string();
            const auto known = !goal_name.empty() && !GW::Map::GetIsMapUnlocked(goes_to) ? QuestHints::Find(goal_name) : nullptr;
            // no way on foot from here: say which unlocked town to travel to by the map first (looked for now and then, not every frame)
            std::string hub;
            auto hub_id = GW::Constants::MapID::None;
            if (!where.empty() && !known) {
                static GW::Constants::MapID hub_from{}, hub_to{}, hub_map{};
                static ULONGLONG hub_at = 0;
                if (hub_from != map_id || hub_to != goes_to || GetTickCount64() - hub_at > 5000) {
                    hub_from = map_id;
                    hub_to = goes_to;
                    hub_at = GetTickCount64();
                    hub_map = WorldMap::FindMapPath(map_id, goes_to).empty() ? WorldMap::TravelHub(map_id, goes_to) : GW::Constants::MapID::None;
                }
                if (hub_map != GW::Constants::MapID::None && hub_from == map_id && hub_to == goes_to) {
                    hub = GameData::MapName(hub_map)->string();
                    hub_id = hub_map;
                }
            }

            // a line that says to travel somewhere is a link, from an outpost, where the game allows it
            const bool in_outpost = GW::Map::GetInstanceType() == GW::Constants::InstanceType::Outpost;
            const auto link = [&](ImFont* face, const std::string& text, const ImU32 colour, const GW::Constants::MapID to) {
                const float height = paint.Measure(face, SMALL, text, right - TEXT_LEFT).y;
                const bool live = in_outpost && to != GW::Constants::MapID::None && to != map_id && GW::Map::GetIsMapUnlocked(to);
                bool hovered = false;
                if (live && paint.Row(y, height, ("Click to travel to " + GameData::MapName(to)->string() + ".").c_str(), hovered)) {
                    GW::GameThread::Enqueue([to] { QuestTracker::TravelTo(to); });
                }
                y += paint.Text(face, SMALL, TEXT_LEFT, y, hovered ? IM_COL32(255, 244, 214, 255) : colour, text, right - TEXT_LEFT) + 3.f;
            };

            if (!options.collapsed) {
                // what is to be done, in italics like a story step, and what is done, struck through, in the order the quest log has them
                const bool anything_left = std::ranges::any_of(steps, [](const auto& objective) { return !objective->completed; });
                y = DrawObjectives(paint, font, italic, steps, y, TEXT_LEFT, right, TextSizes::questObjective, SMALL, led, false);
                if (!anything_left && !steps.empty()) {
                    y += paint.Text(italic, TextSizes::questObjective, TEXT_LEFT, y, TEXT_COLOR, "All objectives complete.", wrap) + 3.f;
                }
                if (steps.empty() && led) {
                    y += paint.Text(italic, SMALL, TEXT_LEFT, y, DONE_COLOR, "Loading the objectives...", wrap) + 3.f;
                }
                y += 2.f;
                // the objective's words and the place you stand in may say which way to go (the portals of an outpost)
                for (const auto& objective : steps) {
                    const auto way = objective->completed ? std::string() : QuestHints::ForObjective(objective->text.string(), GameData::MapName(map_id)->string());
                    if (!way.empty()) {
                        y += paint.Text(italic, SMALL, TEXT_LEFT, y, EVENT_COLOR, way, right - TEXT_LEFT) + 3.f;
                        break;
                    }
                }
                if (!where.empty()) {
                    link(font, "Travel to " + where + ".", SOFT_COLOR, known ? GW::Constants::MapID::None : goes_to); // a place that is shut cannot be travelled to
                }
                if (!hub.empty()) {
                    link(italic, "There is no way on foot from here. Travel to " + hub + " by the map first.", EVENT_COLOR, hub_id);
                }
                if (known) {
                    y += paint.Text(italic, SMALL, TEXT_LEFT, y, IM_COL32(236, 120, 104, 255), goal_name + " is not unlocked yet. " + known->how, right - TEXT_LEFT) + 3.f;
                    // and where that is done: here, one trip by the map away, or not open yet either
                    const auto via_name = GameData::MapName(known->via)->string();
                    if (!via_name.empty()) {
                        std::string where_to;
                        if (known->via == map_id) {
                            where_to = "You are in the " + via_name + ": do it here.";
                        }
                        else if (GW::Map::GetIsMapUnlocked(known->via)) {
                            where_to = "The " + via_name + " is open to you: travel there" + (in_outpost ? " (click here)." : " by the world map (M).");
                        }
                        else {
                            where_to = "The " + via_name + " is not open to you yet either. " + known->via_where;
                        }
                        link(italic, where_to, EVENT_COLOR, known->via);
                    }
                }
                // the way there goes through a mission outpost that is not yours yet: say so, rather than let the door refuse
                if (const auto locked = goes_to != static_cast<GW::Constants::MapID>(0) ? WorldMap::LockedOnTheWay(map_id, goes_to) : GW::Constants::MapID::None; locked != GW::Constants::MapID::None && !(known && locked == goes_to)) {
                    const auto name = GameData::MapName(locked)->string();
                    if (!name.empty()) {
                        y += paint.Text(italic, SMALL, TEXT_LEFT, y, IM_COL32(236, 120, 104, 255), (QuestHints::HowToUnlock(locked, name).empty() ? name + " is not unlocked yet, so its door will stay shut. Finish the missions before it first." : name + " is not unlocked yet. " + QuestHints::HowToUnlock(locked, name)), right - TEXT_LEFT) + 3.f;
                    }
                }
            }
            else {
                // folded: say what is hidden, so that a tracker that shows nothing is not a tracker with nothing to do
                const auto left = static_cast<int>(std::ranges::count_if(steps, [](const auto& objective) { return !objective->completed; }));
                const auto hint = left > 0 ? std::format("{} step{} to do. Click the name to unfold.", left, left == 1 ? "" : "s") : std::string("Click the name to unfold.");
                y += paint.Text(italic, SMALL, TEXT_LEFT, y, DONE_COLOR, hint, wrap) + 3.f;
            }
            // never so short that the marker runs into what follows
            y = std::max(y + 8.f, 90.f);
        }

        // ---- your story quest, on its own orange line ----
        if (story) {
            if (y > 0.f) {
                paint.Separator(y);
            }
            const auto name = QuestName(*story);
            const auto height = std::max(TITLE, paint.Measure(font, TITLE, name, wrap).y);
            const auto row = height + 20.f;
            if (paint.Row(y, row, "Your story quest. Click to make it active.", hovered)) {
                MakeActive(story->quest_id);
            }
            paint.Icon("star", ICON_MIDDLE - 16.f, y + row / 2.f - 16.f, 32.f, 32.f);
            paint.Text(font, TITLE, TEXT_LEFT, y + 10.f, hovered ? TEXT_COLOR : EVENT_COLOR, name, wrap);
            y += row;
            // the way there goes through a mission outpost that is not yours yet
            {
                GW::Vec2f unused;
                const auto target = WorldMap::MarkerPosition(story->map_to, unused) ? story->map_to : story->map_from;
                if (const auto locked = WorldMap::LockedOnTheWay(map_id, target); locked != GW::Constants::MapID::None) {
                    if (const auto locked_name = GameData::MapName(locked)->string(); !locked_name.empty()) {
                        y += paint.Text(italic, SMALL, TEXT_LEFT, y - 9.f, IM_COL32(236, 120, 104, 255), (locked_name + " is not unlocked yet." + (QuestHints::HowToUnlock(locked, locked_name).empty() ? std::string() : " " + QuestHints::HowToUnlock(locked, locked_name))), wrap) + 2.f - 9.f + 9.f;
                    }
                }
            }
            // what is left to do on it, though it is not the active quest and nothing leads you there
            if (options.story_objectives && !story_objectives.empty() && !options.collapsed) {
                y = DrawObjectives(paint, font, italic, story_objectives, y - 9.f, TEXT_LEFT, right, LINE, SMALL, story, true) + 9.f;
            }
        }

        // ---- the other quests here, nearest first ----
        if (!nearby.empty()) {
            if (y > 0.f) {
                paint.Separator(y);
            }
            const auto place = GameData::MapName(map_id)->string();
            const auto heading = paint.Fit(font, TITLE, place.empty() ? std::string("Quests here") : "Quests: " + place, wrap);
            paint.Icon("guide", ICON_MIDDLE - 12.f, y + 6.f, 24.f, 24.f); // the gold heart: what can be done around here
            paint.Text(font, TITLE, TEXT_LEFT, y + 11.f, TEXT_COLOR, heading);
            y += std::max(34.f, TITLE + 14.f);

            const auto shown = area_expanded ? nearby.size() : std::min(nearby.size(), static_cast<size_t>(AREA_LINES));
            for (size_t i = 0; i < shown; i++) {
                const auto& quest = nearby[i];
                const auto distance = options.show_distance && quest.distance >= 0.f ? FormatDistance(quest.distance) : std::string();
                const auto distance_width = distance.empty() ? 0.f : paint.Measure(font, LINE, distance).x;
                if (paint.Row(y, std::max(19.f, LINE + 4.f), "Click to make this your active quest", hovered)) {
                    MakeActive(quest.quest_id);
                }
                paint.Text(font, LINE, TEXT_LEFT, y + 2.f, hovered ? STORY_COLOR : TEXT_COLOR, paint.Fit(font, LINE, quest.name, wrap - distance_width - 10.f));
                if (!distance.empty()) {
                    paint.Text(font, LINE, right - distance_width, y + 2.f, SOFT_COLOR, distance);
                }
                y += std::max(19.f, LINE + 4.f);
            }
            if (nearby.size() > AREA_LINES) {
                if (paint.Row(y, std::max(20.f, TITLE + 4.f), area_expanded ? "Show only the nearest" : "Show them all", hovered)) {
                    area_expanded = !area_expanded;
                }
                paint.Icon("more", ICON_MIDDLE - 0.9f, y, 20.f, 20.f);
                paint.Text(font, TITLE, TEXT_LEFT, y + 2.f, hovered ? STORY_COLOR : TEXT_COLOR, area_expanded ? "Less" : "More");
                y += std::max(20.f, TITLE + 4.f);
            }
        }
        // ---- the items you track: what each still needs, as Guild Wars 2 lists tracked achievements ----
        if (!tracked.empty() && !options.collapsed) {
            if (y > 0.f) {
                paint.Separator(y);
            }
            y += 6.f;
            std::optional<size_t> untrack;
            for (size_t i = 0; i < tracked.size(); i++) {
                const auto& entry = tracked[i];
                const bool ready = ItemTracking::Ready(entry);
                if (const auto picture = ItemTracking::Picture(entry.icon)) {
                    paint.draw_list->AddRectFilled(paint.At(ICON_MIDDLE - 15.f, y + 1.f), paint.At(ICON_MIDDLE + 15.f, y + 31.f), IM_COL32(0, 0, 0, 150));
                    paint.draw_list->AddImage(picture, paint.At(ICON_MIDDLE - 14.f, y + 2.f), paint.At(ICON_MIDDLE + 14.f, y + 30.f));
                }
                // the cross that stops tracking it: Guild Wars 2's close box
                constexpr float CROSS = 18.f;
                const auto cross_min = paint.At(right - CROSS, y + 4.f);
                const auto cross_max = paint.At(right, y + 4.f + CROSS);
                const bool over_cross = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(cross_min, cross_max);
                paint.Image(over_cross ? "gw2/inventory/close_hover.png" : "gw2/inventory/close.png", right - CROSS, y + 4.f, CROSS, CROSS);
                if (over_cross) {
                    GwTooltip::Tip("Stop tracking %s", entry.name.c_str());
                    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && ImGui::GetIO().MouseDragMaxDistanceSqr[0] < 25.f) {
                        untrack = i;
                    }
                }
                const auto title = paint.Fit(font, TITLE, entry.name, wrap - CROSS - 8.f);
                paint.Text(font, TITLE, TEXT_LEFT, y + 6.f, ready ? STORY_COLOR : TEXT_COLOR, title);
                bool over_title = false;
                (void)paint.Row(y, TITLE + 10.f, nullptr, over_title);
                if (over_title && !over_cross) {
                    const auto where = GameData::MapName(static_cast<GW::Constants::MapID>(entry.map))->string();
                    GwTooltip::Tip("%s%s%s", entry.vendor.c_str(), where.empty() ? "" : ", ", where.c_str());
                }
                y += std::max(30.f, TITLE + 12.f);

                // each requirement: what you have of it in your bags, against what it takes; the vault's share after it
                const auto need = [&](IDirect3DTexture9* picture, const uint32_t amount, const ItemTracking::Have have, const std::string& what, const uint32_t sample,
                                      const ItemTracking::Material* material) {
                    const bool enough = have.carried >= amount;
                    const auto color = ItemTracking::AmountColor(amount, have);
                    auto text = std::format("{}/{} {}", std::min(have.carried, 999999u), amount, what);
                    if (!enough && have.stored) {
                        text += std::format(" ({} in the vault)", have.stored);
                    }
                    float x = TEXT_LEFT;
                    if (picture) {
                        paint.draw_list->AddImage(picture, paint.At(x, y + 1.f), paint.At(x + 16.f, y + 17.f));
                        x += 20.f;
                    }
                    paint.Text(font, LINE, x, y + 1.f, color, paint.Fit(font, LINE, text, right - x));
                    // the item's own tooltip, which says how many are in the vault; just the counts when you have none
                    const auto line_height = std::max(18.f, LINE + 4.f);
                    if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(paint.At(TEXT_LEFT, y), paint.At(right, y + line_height))) {
                        const auto note = std::format("{} needed. You carry {}, and {} are in the vault.", amount, have.carried, have.stored);
                        if (material) {
                            ItemTracking::MaterialTooltip(material->slot, material->file, note);
                        }
                        else if (const auto item = sample ? GW::Items::GetItemById(sample) : nullptr) {
                            InventoryWindow::ShopTooltip(item, note.c_str());
                        }
                        else {
                            GwTooltip::Tip("%s\n%u needed. You have none, in your bags or the vault.", what.c_str(), amount);
                        }
                    }
                    y += line_height;
                };
                for (const auto& material : entry.materials) {
                    const auto& what = InventoryWindow::ShopText(ItemTools::MaterialLabel(static_cast<GW::Constants::MaterialSlot>(material.slot)));
                    need(ItemTracking::Picture(material.file), material.amount, ItemTracking::OfMaterial(material.slot), what.empty() ? std::string("materials") : what,
                         ItemTracking::SampleOfMaterial(material.slot), &material);
                }
                if (entry.collect_amount) {
                    need(nullptr, entry.collect_amount, ItemTracking::OfCollectable(entry.collect), entry.collect, ItemTracking::SampleOfCollectable(entry.collect), nullptr);
                }
                if (entry.gold) {
                    const auto gold = ItemTracking::OfGold();
                    const bool enough = gold.carried >= entry.gold;
                    const auto color = ItemTracking::AmountColor(entry.gold, gold);
                    auto text = std::format("{} gold", WithCommas(entry.gold));
                    if (!enough) {
                        text = std::format("{} of {} gold{}", WithCommas(gold.carried), WithCommas(entry.gold), gold.stored ? std::format(" ({} in the vault)", WithCommas(gold.stored)) : std::string());
                    }
                    paint.Image("gw2/inventory/coin_gold.png", TEXT_LEFT, y + 1.f, 16.f, 16.f);
                    paint.Text(font, LINE, TEXT_LEFT + 20.f, y + 1.f, color, paint.Fit(font, LINE, text, right - TEXT_LEFT - 20.f));
                    y += std::max(18.f, LINE + 4.f);
                }
                y += 6.f;
            }
            if (untrack) {
                ItemTracking::Remove(*untrack);
            }
        }
        paint.Separator(y + 7.f);
        ImGui::Dummy({COLUMN * scale, (y + 9.f) * scale});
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
    Toggle("Keep it in the top right corner", &options.docked, "Where Guild Wars 2 has it. Switch off to drag it anywhere.");
    if (options.docked) {
        SliderFloat("Distance from the top", &options.top, 0.f, 600.f, "%.0f px");
    }
    else {
        Toggle("Lock position", &options.lock_move, "Drag the tracker to move it.");
    }
    SliderFloat("Size", &options.size, 0.7f, 1.8f, "%.2f");
    SliderFloat("Dark backing", &options.shade, 0.f, 1.f, "%.2f", "0 leaves only the text, as Guild Wars 2 does.");
    EndCard();

    BeginCard("What it shows", ICON_FA_EYE);
    Toggle("Your story quest", &options.show_story, "Your primary quest, when another one is active.");
    Toggle("What is left to do on it", &options.story_objectives, "Under the story quest, as for the active quest, though nothing leads you there.");
    Toggle("Other quests on this map", &options.show_area_quests, "Nearest first. Click one to make it active.");
    Toggle("Tracked items", &options.show_tracked, "What the items you track still need. Right-click an offer at a crafter, collector or merchant to track it, and click the cross to stop.");
    Toggle("Distances", &options.show_distance);
    Toggle("Arrow points to your quest", &options.arrow_points, "The arrowhead on the swirl turns towards the way to your active quest.");
    Toggle("Where to travel", &options.show_location, "The map the active quest leads to, when you are not on it.");
    Toggle("Folded", &options.collapsed, "Only the active quest's name. Clicking the name does the same.");
    Choice("Completed objectives", &options.completed_objectives, completed_names, 3);
    Toggle("Double-click a quest to travel", &options.double_click_to_travel, "In an outpost, double-click a quest log entry to travel to the closest outpost.");
    EndCard();

    // what has been learned of where quests lead: the game gives that only for the quest that is active
    BeginCard("Learned quest places", ICON_FA_MAP_MARKER_ALT);
    {
        // the Guild Wars Wiki counts 721 quests
        constexpr size_t kQuestsInTheGame = 721;
        const auto known = QuestMarkers::Count();
        size_t in_log = 0;
        size_t in_log_known = 0;
        if (const auto log = GW::QuestMgr::GetQuestLog()) {
            for (const auto& quest : *log) {
                if (!quest.name) {
                    continue;
                }
                in_log++;
                in_log_known += QuestMarkers::Known(quest.quest_id) ? 1 : 0;
            }
        }
        const auto overall = std::min(1.f, static_cast<float>(known) / static_cast<float>(kQuestsInTheGame));
        const auto text = std::format("{} of {} quests, {:.1f}%", known, kQuestsInTheGame, overall * 100.f);
        ImGui::ProgressBar(overall, {-1.f, 0.f}, text.c_str());
        if (in_log) {
            const auto mine = static_cast<float>(in_log_known) / static_cast<float>(in_log);
            const auto mine_text = std::format("In your quest log: {} of {} ({:.0f}%)", in_log_known, in_log, mine * 100.f);
            ImGui::ProgressBar(mine, {-1.f, 0.f}, mine_text.c_str());
        }
        Note("Each time you follow a quest, the place the game marks for it is kept, so that quests you are not following can be shown where they go. It is saved in quest_markers.txt next to your settings.");
    }
    EndCard();
}
