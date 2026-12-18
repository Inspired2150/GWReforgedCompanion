#include "../core/Common.h"
#include "../ui/TextSizes.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/Context/WorldContext.h>
#include <GWCA/GameContainers/Array.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/GameEntities/Quest.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/QuestMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include "../core/EncString.h"
#include "../core/Fonts.h"
#include "../core/GameData.h"
#include "../core/GameText.h"
#include "../core/ItemSearch.h"
#include "../core/Log.h"
#include "../core/QuestGuard.h"
#include "../core/Settings.h"
#include "../core/Textures.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "HeroWidgets.h"
#include "QuestPage.h"
#include "InventoryWindow.h"
#include "QuestTracker.h"

namespace {
    using HeroFrame::Place;
    using namespace HeroWidgets;
    using GW::Constants::QuestID;

    QuestPage::Options options;

    constexpr ImU32 STORY = IM_COL32(178, 174, 164, 255);
    constexpr ImU32 GREEN = IM_COL32(120, 225, 90, 255);
    constexpr ImU32 NAMED = IM_COL32(80, 220, 80, 255); // the names the game picks out in a quest's story

    // ---- the quest log, as the game's thread last saw it ----

    // the current mission is no quest of the log: it is listed over them under a number of its own
    constexpr auto MISSION = static_cast<QuestID>(0xFFFFFFFF);
    constexpr uint32_t OBJECTIVE_FLAG_BULLET = 0x1;
    constexpr uint32_t OBJECTIVE_FLAG_COMPLETED = 0x2;

    struct Entry {
        QuestID id{};
        uint32_t state = 0;
        std::wstring group;
        std::wstring name;
        std::wstring description; // the story and the rewards
        std::wstring objectives;
        std::vector<GameText::Objective> steps; // a mission's objectives, which come one by one
        GW::Constants::MapID to{};
        [[nodiscard]] bool Mission() const { return id == MISSION; }
        [[nodiscard]] bool Completed() const { return (state & 0x2) != 0; }
        [[nodiscard]] bool Primary() const { return (state & 0x20) != 0; }
        // the order of the game's log: the main story first, then the current mission, then the regions' main quests
        [[nodiscard]] int Rank() const { return Mission() ? -1 : Primary() ? 0 : (state & 0x10) ? 1 : (state & 0x40) ? 2 : 3; }
    };

    std::mutex log_mutex;
    std::vector<Entry> quests;
    QuestID active{};
    std::atomic<QuestID> wanted_details{}; // the chosen quest, whose story and objectives should be asked for
    std::atomic<ULONGLONG> drawn_at = 0;   // the page is looked at: the log is worth reading

    // ---- what the page holds ----

    QuestID chosen{};
    bool follow_active = true; // nothing has been chosen since the page came up
    std::set<std::wstring> folded;
    std::atomic<bool> fresh = true;
    QuestID abandoning{};
    char query[64] = ""; // what is typed in the search box

    std::string Decoded(const std::wstring& encoded, const bool raw = false)
    {
        static std::map<std::pair<std::wstring, bool>, std::unique_ptr<EncString>> cache;
        if (encoded.empty()) {
            return {};
        }
        auto& entry = cache[{encoded, raw}];
        if (!entry) {
            entry = std::make_unique<EncString>(encoded.c_str(), !raw);
        }
        return entry->string();
    }

    IDirect3DTexture9* Art(const char* asset)
    {
        static std::map<std::string, IDirect3DTexture9**> cache;
        auto& entry = cache[asset];
        if (!entry) {
            entry = Textures::FromAsset(asset);
        }
        return entry ? *entry : nullptr;
    }

    void Image(const Place& place, const char* asset, const float x, const float y, const float size, const ImU32 tint = IM_COL32_WHITE)
    {
        if (const auto picture = Art(asset)) {
            place.draw_list->AddImage(picture, place.At(x, y), place.At(x + size, y + size), {0.f, 0.f}, {1.f, 1.f}, tint);
        }
    }

    // Words in their colours, wrapped to a width. Returns the height used; with `draw` off, only that.
    float Rich(const Place& place, const float x, const float y, const float width, const float size, const std::vector<GwTooltip::Span>& spans, const ImU32 base, const bool draw = true)
    {
        const auto step = size * std::max(1.25f, Fonts::HudScale());
        float at_x = 0.f;
        float at_y = 0.f;
        for (const auto& span : spans) {
            // the game's white is the body's own colour here
            const auto colour = span.color == IM_COL32_WHITE ? base : span.color;
            size_t from = 0;
            while (from < span.text.size()) {
                const auto space = span.text.find(' ', from);
                const auto to = space == std::string::npos ? span.text.size() : space + 1;
                const auto word = span.text.substr(from, to - from);
                from = to;
                const auto wide = WidthOf(place, size, word);
                if (at_x > 0.f && at_x + WidthOf(place, size, word.substr(0, word.find_last_not_of(' ') + 1)) > width) {
                    at_x = 0.f;
                    at_y += step;
                }
                if (draw) {
                    Write(place, x + at_x, y + at_y, size, colour, word);
                }
                at_x += wide;
            }
        }
        return at_y + step;
    }

    // The band a group's name lies on, its colour by the campaign or the sort of quest, as the Story Journal colours its seasons
    ImU32 GroupColour(const Entry& entry)
    {
        if (entry.Mission()) {
            return IM_COL32(150, 86, 14, 235);
        }
        if (entry.Primary()) {
            return IM_COL32(128, 30, 72, 235);
        }
        if (const auto area = entry.to != GW::Constants::MapID{} ? GW::Map::GetMapInfo(entry.to) : nullptr) {
            switch (area->campaign) {
                case GW::Constants::Campaign::Prophecies: return IM_COL32(74, 104, 20, 235);
                case GW::Constants::Campaign::Factions: return IM_COL32(18, 100, 100, 235);
                case GW::Constants::Campaign::Nightfall: return IM_COL32(132, 92, 18, 235);
                case GW::Constants::Campaign::EyeOfTheNorth: return IM_COL32(20, 62, 118, 235);
                default: break;
            }
        }
        return IM_COL32(58, 58, 66, 235);
    }

    void Band(const Place& place, const float x0, const float y0, const float x1, const float y1, const ImU32 colour)
    {
        const auto dim = (colour & 0x00FFFFFFu) | (static_cast<ImU32>(60) << IM_COL32_A_SHIFT);
        const float mid = x0 + (x1 - x0) * 0.35f;
        place.draw_list->AddRectFilledMultiColor(place.At(x0, y0), place.At(mid, y1), IM_COL32(8, 8, 8, 235), colour, colour, IM_COL32(8, 8, 8, 235));
        place.draw_list->AddRectFilledMultiColor(place.At(mid, y0), place.At(x1, y1), colour, dim, dim, colour);
    }

    void Triangle(const Place& place, const float x, const float y, const bool open)
    {
        if (open) {
            place.draw_list->AddTriangleFilled(place.At(x - 4.f, y - 2.f), place.At(x + 4.f, y - 2.f), place.At(x, y + 3.f), IM_COL32(246, 242, 232, 255));
        }
        else {
            place.draw_list->AddTriangleFilled(place.At(x - 2.f, y - 4.f), place.At(x + 3.f, y), place.At(x - 2.f, y + 4.f), IM_COL32(246, 242, 232, 255));
        }
    }

    constexpr float LIST_LEFT = 156.f;
    constexpr float LIST_RIGHT = 462.f;
    constexpr float BODY_LEFT = 474.f;
    constexpr float BODY_RIGHT = 1085.f;

    std::string TitleOf(const Entry& entry) { return entry.Mission() ? std::string("Mission Objectives") : Decoded(entry.name); }

    std::string GroupName(const Entry& entry)
    {
        if (entry.Mission()) {
            const auto name = Decoded(entry.name);
            return name.empty() ? std::string("Current Mission") : name;
        }
        return entry.group.empty() ? std::string("Quests") : Decoded(entry.group);
    }

    void Choose(const QuestID id)
    {
        chosen = id;
        follow_active = false;
        if (id == MISSION) {
            return;
        }
        // as the game's log: the one looked at becomes the active one
        GW::GameThread::Enqueue([id] { GW::QuestMgr::SetActiveQuestId(id); });
    }

    // Found by its name, group and destination, and by its objectives and story where the game has told them; the words
    // are read as the bags' search reads them
    bool Found(const ItemSearch::Query& wanted, const Entry& entry)
    {
        if (wanted.empty()) {
            return true;
        }
        std::string words = TitleOf(entry) + '\n' + GroupName(entry) + '\n';
        std::string tags = entry.Primary() ? "primary " : "";
        if (entry.Completed()) {
            tags += "done completed ";
        }
        if (entry.to != GW::Constants::MapID{} && GW::Map::GetMapInfo(entry.to)) {
            words += GameData::MapName(entry.to)->string() + '\n';
        }
        for (const auto& objective : entry.Mission() ? entry.steps : GameText::Objectives(entry.objectives.empty() ? nullptr : entry.objectives.c_str())) {
            words += Decoded(objective.encoded) + '\n';
        }
        for (const auto& line : GameText::Lines(Decoded(entry.description, true), NAMED)) {
            words += line.plain + '\n';
        }
        ItemSearch::Text text;
        text.words = ItemSearch::Lower(std::move(words));
        text.tags = std::move(tags);
        return ItemSearch::Matches(wanted, text);
    }

    // The same box as the inventory's: dark, with a stroke of ink under its left end
    void SearchBar(const Place& place, const float y)
    {
        const float right = LIST_RIGHT - 12.f;
        Fill(place, LIST_LEFT, y, right, y + 24.f, IM_COL32(10, 7, 5, 120));
        Rim(place, LIST_LEFT, y, right, y + 24.f, IM_COL32(12, 9, 6, 235));
        if (const auto stroke = Art("gw2/inventory/brush_blob.png")) {
            place.draw_list->AddImage(stroke, place.At(LIST_LEFT - 7.f, y + 22.f), place.At(LIST_LEFT + 168.f, y + 31.f));
        }
        const auto from = place.At(LIST_LEFT + 2.f, y + 1.f);
        ImGui::SetCursorScreenPos(from);
        ImGui::SetNextItemWidth(place.At(right - 2.f, y).x - from.x);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {6.f * place.k, 4.f * place.k});
        ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
        ImGui::PushFont(nullptr, ImGui::GetFontSize() * TextSizes::journalSearch / ImGui::GetStyle().FontScaleMain);
        ImGui::InputTextWithHint("##search", "Search...", query, sizeof(query));
        ImGui::PopFont();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }

    void DrawList(const Place& place, const std::vector<Entry>& list, const QuestID now_active)
    {
        // what is followed now, as the Story Journal says it at the top
        const bool on_mission = !list.empty() && list.front().Mission();
        const auto current = on_mission ? list.begin() : std::ranges::find(list, now_active, &Entry::id);
        Image(place, "gw2/journal/star_active.png", LIST_LEFT + 2.f, 108.f, 48.f);
        Write(place, LIST_LEFT + 60.f, 112.f, 16.f * TextSizes::journalStatus, WHITE, "Currently:");
        place.draw_list->PushClipRect(place.At(LIST_LEFT + 60.f, 130.f), place.At(LIST_RIGHT, 156.f), true);
        Write(place, LIST_LEFT + 60.f, 134.f, TextSizes::journalList, GREEN, current == list.end() ? std::string("No quest") : on_mission ? GroupName(*current) : Decoded(current->name));
        place.draw_list->PopClipRect();

        SearchBar(place, 164.f);
        const auto wanted = ItemSearch::Parse(query);
        const bool searching = !wanted.empty();

        constexpr float TOP = 200.f;
        constexpr float BOTTOM = 782.f;
        const auto from = place.At(LIST_LEFT, TOP);
        const auto to = place.At(LIST_RIGHT, BOTTOM);
        ImGui::SetCursorScreenPos(from);
        if (ImGui::BeginChild("##quests", {to.x - from.x, to.y - from.y}, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground)) {
            const auto start = ImGui::GetCursorScreenPos();
            auto inner = place;
            inner.draw_list = ImGui::GetWindowDrawList();
            inner.origin = {start.x - (LIST_LEFT - HeroFrame::LEFT) * place.k, start.y - (TOP - HeroFrame::TOP) * place.k};
            const float right = LIST_RIGHT - 12.f;
            float y = TOP;
            const std::wstring* group = nullptr;
            bool open = true;
            int number = 0;
            bool any = false;
            for (const auto& entry : list) {
                ImGui::PushID(number++);
                if (!Found(wanted, entry)) {
                    ImGui::PopID();
                    continue;
                }
                any = true;
                if (!group || *group != entry.group) {
                    group = &entry.group;
                    // a search looks into folded groups too
                    open = searching || !folded.contains(entry.group);
                    const bool clicked = Hit(inner, "##group", LIST_LEFT, y, right, y + 30.f);
                    Band(inner, LIST_LEFT, y, right, y + 30.f, GroupColour(entry));
                    Triangle(inner, LIST_LEFT + 10.f, y + 15.f, open);
                    Write(inner, LIST_LEFT + 22.f, y + 7.f, TextSizes::journalGroup, ImGui::IsItemHovered() ? IM_COL32_WHITE : CREAM, GroupName(entry));
                    if (clicked && !searching) {
                        if (open) {
                            folded.insert(entry.group);
                        }
                        else {
                            folded.erase(entry.group);
                        }
                    }
                    y += 31.f;
                }
                if (open) {
                    const bool is_active = entry.id == now_active || entry.Mission();
                    const bool is_chosen = entry.id == chosen;
                    const bool clicked = Hit(inner, "##quest", LIST_LEFT, y, right, y + 28.f);
                    const bool hovered = ImGui::IsItemHovered();
                    if (is_active) {
                        Band(inner, LIST_LEFT, y, right, y + 28.f, IM_COL32(72, 128, 30, 220));
                    }
                    else {
                        Fill(inner, LIST_LEFT, y, right, y + 28.f, is_chosen ? IM_COL32(96, 82, 52, 200) : hovered ? IM_COL32(52, 46, 36, 210) : IM_COL32(12, 11, 10, 180));
                    }
                    if (is_active || entry.Completed()) {
                        Image(inner, is_active ? "gw2/journal/star_active.png" : "gw2/journal/star.png", LIST_LEFT + 4.f, y + 4.f, 20.f);
                    }
                    inner.draw_list->PushClipRect(inner.At(LIST_LEFT + 28.f, y), inner.At(right - 4.f, y + 28.f), true);
                    Write(inner, LIST_LEFT + 30.f, y + 7.f, TextSizes::journalList, is_active ? GREEN : entry.Completed() ? CREAM : WHITE, TitleOf(entry));
                    inner.draw_list->PopClipRect();
                    if (hovered && entry.Completed()) {
                        Tip("Done: go and claim the reward");
                    }
                    if (hovered && QuestTracker::DoubleClickTravels() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && GW::Map::GetInstanceType() == GW::Constants::InstanceType::Outpost) {
                        GW::GameThread::Enqueue([to = entry.to] { QuestTracker::TravelTo(to); });
                    }
                    else if (clicked) {
                        Choose(entry.id);
                    }
                    y += 29.f;
                }
                ImGui::PopID();
            }
            if (!any) {
                Write(inner, LIST_LEFT + 10.f, y + 8.f, TextSizes::journalList, MUTED, list.empty() ? "Your quest log is empty." : "Nothing in your log matches.");
            }
            ImGui::SetCursorScreenPos(start);
            ImGui::Dummy({1.f, (y - TOP) * place.k});
        }
        ImGui::EndChild();
    }

    struct Reward {
        std::string words;
        const char* art = nullptr;
    };

    // The story's lines, and what follows "Reward:" taken out as the rewards
    void Split(const std::string& raw, std::vector<GameText::Line>& story, std::vector<Reward>& rewards)
    {
        bool rewarding = false;
        for (auto& line : GameText::Lines(raw, NAMED)) {
            auto words = line.plain;
            words.erase(0, words.find_first_not_of(' '));
            if (!rewarding && words.starts_with("Reward")) {
                rewarding = true;
                const auto colon = words.find(':');
                words = colon == std::string::npos ? std::string() : words.substr(colon + 1);
                words.erase(0, words.find_first_not_of(' '));
                if (words.empty()) {
                    continue;
                }
            }
            if (!rewarding) {
                story.push_back(std::move(line));
                continue;
            }
            Reward reward{words};
            const auto has = [&words](const char* part) { return words.find(part) != std::string::npos; };
            reward.art = has("Experience")    ? "gw2/experience.png"
                         : has("Skill Point") ? "gw2/skill_point.png"
                         : has("Gold") || has("Platinum") ? "gw2/inventory/coin_gold.png"
                         : has("Kurzick")     ? "gw2/inventory/faction_kurzick.png"
                         : has("Luxon")       ? "gw2/inventory/faction_luxon.png"
                         : has("Balthazar")   ? "gw2/inventory/faction_balthazar.png"
                         : has("Imperial")    ? "gw2/inventory/faction_imperial.png"
                                              : nullptr;
            rewards.push_back(std::move(reward));
        }
    }

    // Guild Wars 2's pale button with a red "no" sign, for giving a quest up
    bool AbandonButton(const Place& place, const float x, const float y, const bool enabled)
    {
        const bool clicked = Hit(place, "##abandon", x, y, x + 168.f, y + 34.f) && enabled;
        const bool hovered = ImGui::IsItemHovered();
        Fill(place, x, y, x + 168.f, y + 34.f, !enabled ? IM_COL32(90, 86, 78, 230) : hovered ? IM_COL32(232, 224, 204, 255) : IM_COL32(204, 196, 176, 255));
        Rim(place, x, y, x + 168.f, y + 34.f, IM_COL32(0, 0, 0, 255), 2.f);
        const auto centre = place.At(x + 20.f, y + 17.f);
        const auto radius = 9.f * place.k;
        const auto red = enabled ? IM_COL32(128, 22, 16, 255) : IM_COL32(60, 40, 36, 255);
        place.draw_list->AddCircle(centre, radius, red, 24, 3.f * place.k);
        place.draw_list->AddLine({centre.x - radius * 0.7f, centre.y - radius * 0.7f}, {centre.x + radius * 0.7f, centre.y + radius * 0.7f}, red, 3.f * place.k);
        const auto font = Fonts::Quest();
        const auto pixels = (15.f / 14.f) * TextSizes::heroButton / 1.15f * place.k * Fonts::HudScale();
        place.draw_list->AddText(font, pixels, place.At(x + 38.f, y + 9.f), enabled ? IM_COL32(22, 18, 12, 255) : IM_COL32(40, 36, 30, 255), "Abandon Quest");
        if (hovered && !enabled) {
            Tip("The main story's quests are not given up.");
        }
        return clicked;
    }

    void DrawQuest(const Place& place, const Entry& entry)
    {
        std::vector<GameText::Line> story;
        std::vector<Reward> rewards;
        Split(Decoded(entry.description, true), story, rewards);

        // the head: the group, the quest, and where it leads
        Plate(place, BODY_LEFT, 104.f, BODY_RIGHT, 186.f, 120);
        const auto colour = GroupColour(entry) | (static_cast<ImU32>(255) << IM_COL32_A_SHIFT);
        place.draw_list->AddRectFilledMultiColor(place.At(BODY_LEFT + 1.f, 105.f), place.At(BODY_LEFT + 380.f, 185.f), (colour & 0x00FFFFFFu) | (static_cast<ImU32>(130) << IM_COL32_A_SHIFT), colour & 0x00FFFFFFu,
                                                 colour & 0x00FFFFFFu, (colour & 0x00FFFFFFu) | (static_cast<ImU32>(130) << IM_COL32_A_SHIFT));
        Write(place, BODY_LEFT + 14.f, 122.f, TextSizes::journalList, IM_COL32(236, 160, 190, 255), GroupName(entry));
        std::string where;
        if (entry.to != GW::Constants::MapID{} && GW::Map::GetMapInfo(entry.to)) {
            where = GameData::MapName(entry.to)->string();
        }
        const auto where_width = where.empty() ? 0.f : WidthOf(place, TextSizes::journalPlace, where);
        Write(place, BODY_RIGHT - 14.f - where_width, 150.f, TextSizes::journalPlace, CREAM, where);
        place.draw_list->PushClipRect(place.At(BODY_LEFT, 140.f), place.At(BODY_RIGHT - 30.f - where_width, 184.f), true);
        Write(place, BODY_LEFT + 14.f, 142.f, TextSizes::journalTitle, WHITE, TitleOf(entry));
        place.draw_list->PopClipRect();

        // what can be done with it (a mission is neither given up nor travelled to: you are there)
        if (!entry.Mission() && AbandonButton(place, BODY_LEFT + 6.f, 196.f, !entry.Primary())) {
            abandoning = entry.id;
            ImGui::OpenPopup("##abandon_quest");
        }
        const bool outpost = GW::Map::GetInstanceType() == GW::Constants::InstanceType::Outpost;
        if (!where.empty()) {
            const auto label = "Travel to " + where;
            const auto width = std::min(300.f, WidthOf(place, TextSizes::heroButton, label) + 24.f);
            if (Button(place, "##travel", BODY_LEFT + 182.f, 196.f, width, 34.f, label, false, outpost)) {
                GW::GameThread::Enqueue([to = entry.to] { QuestTracker::TravelTo(to); });
            }
        }

        const bool paid = !rewards.empty();
        const float text_right = paid ? 872.f : BODY_RIGHT;
        const float TOP = entry.Mission() ? 200.f : 240.f;
        constexpr float BOTTOM = 782.f;
        const auto from = place.At(BODY_LEFT, TOP);
        const auto to = place.At(text_right, BOTTOM);
        ImGui::SetCursorScreenPos(from);
        if (ImGui::BeginChild("##story", {to.x - from.x, to.y - from.y}, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground)) {
            static QuestID last{};
            if (last != entry.id) {
                last = entry.id;
                ImGui::SetScrollY(0.f);
            }
            const auto start = ImGui::GetCursorScreenPos();
            auto inner = place;
            inner.draw_list = ImGui::GetWindowDrawList();
            inner.origin = {start.x - (BODY_LEFT - HeroFrame::LEFT) * place.k, start.y - (TOP - HeroFrame::TOP) * place.k};
            const float width = text_right - BODY_LEFT - 24.f;
            float y = TOP + 4.f;
            if (entry.Completed()) {
                Image(inner, "gw2/journal/star_active.png", BODY_LEFT + 4.f, y - 2.f, 22.f);
                Write(inner, BODY_LEFT + 30.f, y + 1.f, 17.f * TextSizes::journalStatus, GREEN, "Done: go and claim the reward");
                y += 30.f;
            }
            for (const auto& objective : entry.Mission() ? entry.steps : GameText::Objectives(entry.objectives.empty() ? nullptr : entry.objectives.c_str())) {
                const auto words = Decoded(objective.encoded);
                if (words.empty()) {
                    continue;
                }
                const float indent = objective.plain ? 6.f : 28.f;
                const float room = width + 4.f - indent;
                if (!objective.plain) {
                    Image(inner, objective.done ? "gw2/journal/star.png" : "gw2/journal/star_active.png", BODY_LEFT + 4.f, y - 1.f, 18.f, objective.done ? IM_COL32(150, 150, 150, 255) : IM_COL32_WHITE);
                }
                const auto height = Rich(inner, BODY_LEFT + indent, y, room, TextSizes::journalGoal, {{words, objective.done ? MUTED : WHITE}}, WHITE);
                if (objective.done) {
                    const auto struck = std::min(room, WidthOf(inner, TextSizes::journalGoal, words));
                    inner.draw_list->AddLine(inner.At(BODY_LEFT + indent, y + TextSizes::journalGoal * 0.6f), inner.At(BODY_LEFT + indent + struck, y + TextSizes::journalGoal * 0.6f), MUTED, std::max(1.f, inner.k));
                }
                y += height + 6.f;
            }
            if (entry.Mission()) {
                ImGui::SetCursorScreenPos(start);
                ImGui::Dummy({1.f, (y - TOP) * place.k});
                ImGui::EndChild();
                return;
            }
            y += 4.f;
            inner.draw_list->AddLine(inner.At(BODY_LEFT + 4.f, y), inner.At(BODY_LEFT + width, y), IM_COL32(200, 190, 170, 90));
            y += 14.f;
            for (const auto& line : story) {
                // "Pehai (Gate of Torment):" is who speaks
                const bool speaker = !line.plain.empty() && line.plain.back() == ':';
                auto spans = line.spans;
                if (speaker) {
                    for (auto& span : spans) {
                        span.color = GOLD;
                    }
                }
                y += Rich(inner, BODY_LEFT + 6.f, y, width - 6.f, TextSizes::journalBody, spans, STORY) + (speaker ? 2.f : 10.f);
            }
            if (story.empty()) {
                Write(inner, BODY_LEFT + 6.f, y, TextSizes::journalBody, MUTED, entry.description.empty() ? "The game has not told this quest's story yet." : "...");
                y += 20.f;
            }
            ImGui::SetCursorScreenPos(start);
            ImGui::Dummy({1.f, (y - TOP) * place.k});
        }
        ImGui::EndChild();

        if (paid) {
            Plate(place, 882.f, 240.f, BODY_RIGHT, 270.f, 200);
            Write(place, 892.f, 246.f, TextSizes::journalGroup, WHITE, "Rewards");
            float y = 278.f;
            for (const auto& reward : rewards) {
                // each box is as tall as its words come to, which wrap to its width; one with no picture uses the room left for it
                const float text_x = reward.art ? 926.f : 892.f;
                const float text_wide = BODY_RIGHT - text_x - 6.f;
                const float text_tall = Rich(place, text_x, y, text_wide, TextSizes::journalReward, {{reward.words, CREAM}}, CREAM, false);
                const float tall = std::max(40.f, text_tall + 14.f);
                if (y + tall > BOTTOM) {
                    break;
                }
                Plate(place, 882.f, y, BODY_RIGHT, y + tall, 130);
                if (reward.art) {
                    Image(place, reward.art, 888.f, y + (tall - 30.f) / 2.f, 30.f);
                }
                Rich(place, text_x, y + (tall - text_tall) / 2.f + 1.f, text_wide, TextSizes::journalReward, {{reward.words, CREAM}}, CREAM);
                y += tall + 4.f;
            }
        }

        ImGui::SetNextWindowPos(place.At((BODY_LEFT + BODY_RIGHT) / 2.f, 400.f), ImGuiCond_Appearing, {0.5f, 0.5f});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {18.f * place.k, 14.f * place.k});
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.f);
        ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(16, 14, 13, 252));
        ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, IM_COL32(0, 0, 0, 90));
        if (ImGui::BeginPopupModal("##abandon_quest", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
            ImGui::PushFont(Fonts::Quest(), ImGui::GetFontSize() * TextSizes::journalSearch / ImGui::GetStyle().FontScaleMain);
            ImGui::TextUnformatted(("Abandon \"" + Decoded(entry.name) + "\"?").c_str());
            if (ImGui::Button("Abandon", {110.f * place.k, 0.f}) && abandoning == entry.id) {
                GW::GameThread::Enqueue([id = entry.id] { GW::QuestMgr::AbandonQuestId(id); });
                follow_active = true;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Keep it", {110.f * place.k, 0.f})) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopFont();
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(2);
    }
} // namespace

void QuestPage::Init()
{
    Settings::Register("Quest Page", &options);
    CompanionWindow::RegisterPage("Quest Page", ICON_FA_SCROLL, "Your quest log, in the Hero window", [this] { DrawSettings(); }, 17.6f);
}

const WindowLook& QuestPage::Look() const { return options.look; }

bool QuestPage::Enabled() const { return options.replace; }

void QuestPage::Opened() { fresh.store(true); }

void QuestPage::Update(float)
{
    static ULONGLONG read_at = 0;
    const auto now = GetTickCount64();
    if (now - drawn_at.load() > 1000 || now - read_at < 200) {
        return;
    }
    read_at = now;
    std::vector<Entry> found;
    if (const auto world = GW::GetWorldContext(); world && GW::Map::GetInstanceType() == GW::Constants::InstanceType::Explorable) {
        Entry mission;
        mission.id = MISSION;
        // all of them, bulleted or not: some missions give their objective as a plain line, which the game's log shows too
        std::wstring kinds;
        for (const auto& objective : world->mission_objectives) {
            if (objective.enc_str && *objective.enc_str) {
                mission.steps.push_back({objective.enc_str, (objective.type & OBJECTIVE_FLAG_COMPLETED) != 0, (objective.type & OBJECTIVE_FLAG_BULLET) == 0});
                kinds += L' ' + std::to_wstring(objective.type);
            }
        }
        static std::wstring told;
        if (told != kinds) {
            told = kinds;
            Log::Log("quest page: %zu mission objectives, of kinds%ls", mission.steps.size(), kinds.c_str());
        }
        if (!mission.steps.empty()) {
            wchar_t name[16] = {};
            if (const auto area = GW::Map::GetCurrentMapInfo(); area && area->name_id && GW::UI::UInt32ToEncStr(area->name_id, name, std::size(name))) {
                mission.name = name;
            }
            found.push_back(std::move(mission));
        }
    }
    if (const auto log = GW::QuestMgr::GetQuestLog()) {
        for (const auto& quest : *log) {
            Entry entry;
            entry.id = quest.quest_id;
            entry.state = quest.log_state;
            wchar_t group[256] = {};
            if (GW::QuestMgr::GetQuestEntryGroupName(quest.quest_id, group, std::size(group))) {
                entry.group = group;
            }
            entry.name = quest.name ? quest.name : L"";
            entry.description = quest.description ? quest.description : L"";
            entry.objectives = quest.objectives ? quest.objectives : L"";
            entry.to = quest.map_to;
            found.push_back(std::move(entry));
        }
    }
    // the chosen quest's story and objectives are asked for when they are not there
    if (const auto id = wanted_details.load(); id != QuestID{}) {
        if (const auto quest = GW::QuestMgr::GetQuest(id); quest && (!quest->description || !quest->objectives)) {
            QuestGuard::RequestInfo(quest);
        }
    }
    std::scoped_lock lock(log_mutex);
    quests = std::move(found);
    active = QuestGuard::ActiveQuestId();
}

void QuestPage::DrawContent(const HeroFrame::Place& place)
{
    drawn_at.store(GetTickCount64());
    if (fresh.exchange(false)) {
        follow_active = true;
    }
    std::vector<Entry> list;
    QuestID now_active{};
    {
        std::scoped_lock lock(log_mutex);
        list = quests;
        now_active = active;
    }
    // by the game's ranking of the groups, then the groups and the quests by name
    std::ranges::stable_sort(list, [](const Entry& a, const Entry& b) {
        if (a.Rank() != b.Rank()) {
            return a.Rank() < b.Rank();
        }
        if (a.group != b.group) {
            return Decoded(a.group) < Decoded(b.group);
        }
        return Decoded(a.name) < Decoded(b.name);
    });
    if (follow_active || std::ranges::find(list, chosen, &Entry::id) == list.end()) {
        // in a mission, that is what is at hand
        const bool on_mission = !list.empty() && list.front().Mission();
        chosen = on_mission ? MISSION : std::ranges::find(list, now_active, &Entry::id) != list.end() ? now_active : list.empty() ? QuestID{} : list.front().id;
    }
    wanted_details.store(chosen);

    PushStyle(place.k);
    if (Region("##quest_list", place, LIST_LEFT - 4.f, 102.f, LIST_RIGHT + 4.f, 786.f, false)) {
        auto here = place;
        here.draw_list = ImGui::GetWindowDrawList();
        DrawList(here, list, now_active);
    }
    ImGui::End();
    if (Region("##quest_body", place, BODY_LEFT - 3.f, 102.f, BODY_RIGHT + 4.f, 786.f, false)) {
        auto here = place;
        here.draw_list = ImGui::GetWindowDrawList();
        if (const auto shown = std::ranges::find(list, chosen, &Entry::id); shown != list.end()) {
            DrawQuest(here, *shown);
        }
    }
    ImGui::End();
    PopStyle();
}

void QuestPage::DrawSettings()
{
    using namespace GwUi;
    BeginCard("Quest page", ICON_FA_SCROLL);
    Toggle("Open the Hero window's Quest Log with the quest log's key (J)", &options.replace,
           "Your quests by group, with the chosen one's objectives, story and rewards. Clicking a quest makes it the active one, as in the game's log. Turn off to get the game's window back.");
    EndCard();
    WindowLooks::Card("Quest page: look", options.look, &InventoryWindow::WindowSize(), 0.7f, 1.6f, "The Hero window's size, shared by all its pages so that it stays put when you turn them.");
}
