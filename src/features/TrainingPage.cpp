#include "../core/Common.h"
#include "../ui/TextSizes.h"

#include <GWCA/Constants/Constants.h>
#include <GWCA/Context/WorldContext.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/Skill.h>
#include <GWCA/GameEntities/Title.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/GameThreadMgr.h>
#include <GWCA/Managers/PlayerMgr.h>
#include <GWCA/Managers/SkillbarMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include "../core/EncString.h"
#include "../core/Experience.h"
#include "../core/Fonts.h"
#include "../core/GwCheckBox.h"
#include "../core/Log.h"
#include "../core/PartyMembers.h"
#include "../core/Settings.h"
#include "../core/Text.h"
#include "../core/Textures.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "HeroWidgets.h"
#include "InventoryWindow.h"
#include "TrainingPage.h"

namespace {
    using HeroFrame::Place;
    using namespace HeroWidgets;
    using GW::Constants::TitleID;

    TrainingPage::Options options;

    constexpr ImU32 XP_GREEN = IM_COL32(96, 170, 60, 255);
    constexpr ImU32 BAR = IM_COL32(236, 232, 160, 255);
    constexpr ImU32 BAR_DONE = IM_COL32(230, 180, 70, 255);
    constexpr ImU32 SHOWN = IM_COL32(120, 225, 90, 255);

    constexpr const char* PROFESSIONS[11] = {"Common", "Warrior", "Ranger", "Monk", "Necromancer", "Mesmer", "Elementalist", "Assassin", "Ritualist", "Paragon", "Dervish"};

    // in the order of the game's Hero window
    struct FactionKind {
        const char* name;
        const char* art;
    };
    constexpr FactionKind FACTIONS[4] = {
        {"Balthazar", "gw2/inventory/faction_balthazar.png"},
        {"Kurzick", "gw2/inventory/faction_kurzick.png"},
        {"Luxon", "gw2/inventory/faction_luxon.png"},
        {"Imperial", "gw2/inventory/faction_imperial.png"},
    };

    // ---- the character, as the game's thread last saw it ----

    struct Track {
        TitleID id{};
        uint32_t name_id = 0;
        std::wstring tier; // the rank's own name
        std::wstring line; // the game's words for the progress ("4,069 promotion points")
        uint32_t points = 0;
        uint32_t next = 0; // the points the next rank takes
        uint32_t rank = 0;
        uint32_t ranks = 0;
        bool percentage = false; // counted in tenths of a percent
        bool account = false;    // shared by the whole account, not this character's own
        [[nodiscard]] bool Maxed() const { return next == 0xFFFFFFFF || (ranks && rank >= ranks); }
        [[nodiscard]] float Fraction() const
        {
            if (Maxed()) {
                return 1.f;
            }
            const auto most = percentage ? 1000u : next;
            return most ? std::min(1.f, static_cast<float>(points) / static_cast<float>(most)) : 0.f;
        }
    };

    struct Count {
        uint32_t has = 0;
        uint32_t of = 0;
        [[nodiscard]] float Fraction() const { return of ? static_cast<float>(has) / static_cast<float>(of) : 0.f; }
    };

    struct Purse {
        uint32_t held = 0;
        uint32_t most = 0;
        uint32_t earned = 0;
        [[nodiscard]] float Fraction() const { return most ? std::min(1.f, static_cast<float>(held) / static_cast<float>(most)) : 0.f; }
    };

    struct Snapshot {
        bool ready = false;
        std::wstring name;
        uint32_t primary = 0;
        uint32_t secondary = 0;
        uint32_t level = 0;
        uint32_t skill_points = 0;
        uint32_t experience = 0;
        Purse purses[4];
        std::vector<Track> titles;
        uint32_t shown_title = 0xFF;
        // what the account has unlocked, by profession
        Count skills[11];
        Count elites[11];
    };

    std::mutex snapshot_mutex;
    Snapshot snapshot;
    std::atomic<ULONGLONG> drawn_at = 0; // the page is looked at: the character is worth reading

    // ---- what the page holds ----

    enum class Kind { Faction, Title, Skills, Elites, Tournament };
    Kind chosen_kind = Kind::Faction;
    uint32_t chosen = 0; // the faction, or the title's number
    bool open_section[4] = {true, true, false, false};

    std::wstring Number(const uint32_t value)
    {
        wchar_t encoded[8] = {};
        return GW::UI::UInt32ToEncStr(value, encoded, std::size(encoded)) ? std::wstring(encoded) : std::wstring();
    }

    // The words under a title's bar, put together as the game does (and GWToolbox++'s title tracker)
    std::wstring ProgressLine(const GW::Title& title, const bool percentage)
    {
        if (!title.points_desc || !*title.points_desc) {
            return {};
        }
        std::wstring line = title.points_desc;
        if (percentage) {
            const auto tenths = std::min<uint32_t>(title.current_points, 1000u);
            line += L"\x10a\x8101\x379\x101";
            line += Number(tenths / 10);
            line += L"\x102";
            line += Number(tenths % 10);
        }
        else {
            line += L"\x10a\x104\x101";
            line += Number(title.current_points);
        }
        line += L"\x1";
        return line;
    }

    std::string Grouped(const uint32_t value)
    {
        auto digits = std::to_string(value);
        for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3) {
            digits.insert(static_cast<size_t>(at), 1, ',');
        }
        return digits;
    }

    std::string Percent(const float fraction) { return std::format("{:.1f}%", fraction * 100.f); }

    std::string Decoded(const std::wstring& encoded)
    {
        static std::map<std::wstring, std::unique_ptr<EncString>> cache;
        if (encoded.empty()) {
            return {};
        }
        // a title's line changes with every point: what is no longer shown is let go of
        if (cache.size() > 400) {
            cache.clear();
        }
        auto& entry = cache[encoded];
        if (!entry) {
            entry = std::make_unique<EncString>(encoded.c_str());
        }
        return entry->string();
    }

    std::string NameOf(const uint32_t name_id)
    {
        static std::map<uint32_t, std::unique_ptr<EncString>> cache;
        if (!name_id) {
            return {};
        }
        auto& entry = cache[name_id];
        if (!entry) {
            entry = std::make_unique<EncString>(name_id);
        }
        return entry->string();
    }

    // "Sunspear General (7)", as the game lists it; before the first rank, the title's own name
    std::string Label(const Track& track)
    {
        const auto tier = track.rank ? Decoded(track.tier) : std::string();
        return tier.empty() ? NameOf(track.name_id) : std::format("{} ({})", tier, track.rank);
    }

    std::string Value(const Track& track) { return track.percentage ? Percent(static_cast<float>(track.points) / 1000.f) : Grouped(track.points); }

    IDirect3DTexture9* Art(const char* asset)
    {
        static std::map<std::string, IDirect3DTexture9**> cache;
        auto& entry = cache[asset];
        if (!entry) {
            entry = Textures::FromAsset(asset);
        }
        return entry ? *entry : nullptr;
    }

    void Image(const Place& place, IDirect3DTexture9* picture, const float x, const float y, const float size)
    {
        if (picture) {
            place.draw_list->AddImage(picture, place.At(x, y), place.At(x + size, y + size));
        }
    }

    void Centred(const Place& place, const float x, const float y, const float size, const ImU32 colour, const std::string& words)
    {
        Write(place, x - WidthOf(place, size, words) / 2.f, y, size, colour, words);
    }

    void Triangle(const Place& place, const float x, const float y, const bool open)
    {
        if (open) {
            place.draw_list->AddTriangleFilled(place.At(x - 5.f, y - 3.f), place.At(x + 5.f, y - 3.f), place.At(x, y + 4.f), IM_COL32(246, 242, 232, 255));
        }
        else {
            place.draw_list->AddTriangleFilled(place.At(x - 3.f, y - 5.f), place.At(x + 4.f, y), place.At(x - 3.f, y + 5.f), IM_COL32(246, 242, 232, 255));
        }
    }

    void Bar(const Place& place, const float x0, const float y0, const float x1, const float y1, const float fraction, const ImU32 colour)
    {
        Fill(place, x0, y0, x1, y1, IM_COL32(0, 0, 0, 220));
        if (fraction > 0.f) {
            Fill(place, x0, y0, x0 + (x1 - x0) * std::min(1.f, fraction), y1, colour);
        }
    }

    constexpr float LIST_LEFT = 156.f;
    constexpr float LIST_RIGHT = 462.f;
    constexpr float BODY_LEFT = 474.f;
    constexpr float BODY_RIGHT = 1085.f;
    constexpr float MIDDLE = (BODY_LEFT + BODY_RIGHT) / 2.f;

    void SetShownTitle(const TitleID id, const bool show)
    {
        GW::GameThread::Enqueue([id, show] {
            if (show) {
                GW::PlayerMgr::SetActiveTitle(id);
            }
            else {
                GW::PlayerMgr::RemoveActiveTitle();
            }
        });
    }

    // ---- the left side: who you are, and the list ----

    void DrawHead(const Place& place, const Snapshot& data)
    {
        const auto members = Party::Members();
        if (!members.empty()) {
            if (const auto portrait = Party::PortraitOf(members.front())) {
                Image(place, *portrait, LIST_LEFT + 2.f, 106.f, 54.f);
                Rim(place, LIST_LEFT + 2.f, 106.f, LIST_LEFT + 56.f, 160.f, IM_COL32(0, 0, 0, 230), 2.f);
            }
        }
        place.draw_list->PushClipRect(place.At(LIST_LEFT + 66.f, 104.f), place.At(LIST_RIGHT, 162.f), true);
        Write(place, LIST_LEFT + 66.f, 112.f, 18.f * TextSizes::trainingDetail, CREAM, Text::Utf8(data.name));
        std::string professions = data.primary && data.primary < 11 ? PROFESSIONS[data.primary] : "";
        if (data.secondary && data.secondary < 11) {
            professions += std::string(" / ") + PROFESSIONS[data.secondary];
        }
        Write(place, LIST_LEFT + 66.f, 138.f, TextSizes::trainingLabel, MUTED, professions);
        place.draw_list->PopClipRect();

        Write(place, LIST_LEFT + 2.f, 170.f, 15.f * TextSizes::trainingDetail, CREAM, std::format("Level {}", data.level));
        const auto points = Grouped(data.skill_points);
        const float points_x = LIST_RIGHT - 4.f - WidthOf(place, 17.f * TextSizes::trainingDetail, points);
        Write(place, points_x, 168.f, 17.f * TextSizes::trainingDetail, WHITE, points);
        Image(place, Art("gw2/skill_point.png"), points_x - 24.f, 167.f, 20.f);
        Hit(place, "##points", points_x - 26.f, 164.f, LIST_RIGHT, 188.f);
        if (ImGui::IsItemHovered()) {
            Tip("Skill points to spend");
        }

        const auto progress = Experience::Of(data.experience);
        Bar(place, LIST_LEFT + 2.f, 192.f, LIST_RIGHT - 2.f, 210.f, progress.fraction, XP_GREEN);
        Centred(place, (LIST_LEFT + LIST_RIGHT) / 2.f, 194.f, 13.f * TextSizes::trainingDetail, WHITE, Grouped(data.experience) + " xp");
        Hit(place, "##experience", LIST_LEFT, 190.f, LIST_RIGHT, 212.f);
        if (ImGui::IsItemHovered()) {
            const auto towards = progress.at_max_level ? std::string("the next skill point") : std::format("level {}", progress.next_level);
            Tip(std::format("{} of {} to {}", Grouped(progress.into), Grouped(progress.needed), towards));
        }
    }

    // A row of the list: its band, name, figure and thin bar. True when picked.
    bool Row(const Place& place, const float y, const float from, const std::string& label, const std::string& value, const float fraction, const ImU32 colour, const bool is_chosen, const ImU32 label_colour = WHITE)
    {
        const float right = LIST_RIGHT - 12.f;
        const bool clicked = Hit(place, "##row", from, y, right, y + 42.f);
        const bool hovered = ImGui::IsItemHovered();
        Fill(place, LIST_LEFT, y, right, y + 42.f, is_chosen ? IM_COL32(120, 100, 56, 160) : hovered ? IM_COL32(52, 46, 36, 190) : IM_COL32(12, 11, 10, 130));
        const float value_x = right - 6.f - WidthOf(place, TextSizes::trainingNumber, value);
        Write(place, value_x, y + 8.f, TextSizes::trainingNumber, MUTED, value);
        place.draw_list->PushClipRect(place.At(from, y), place.At(value_x - 6.f, y + 30.f), true);
        Write(place, from + 8.f, y + 7.f, TextSizes::trainingLabel, label_colour, label);
        place.draw_list->PopClipRect();
        Bar(place, from + 8.f, y + 29.f, right - 6.f, y + 34.f, fraction, colour);
        return clicked;
    }

    void Heading(const Place& place, float& y, const int section, const char* label)
    {
        const float right = LIST_RIGHT - 12.f;
        ImGui::PushID(section);
        const bool clicked = Hit(place, "##section", LIST_LEFT, y, right, y + 30.f);
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();
        Fill(place, LIST_LEFT, y, right, y + 30.f, IM_COL32(14, 11, 9, 240));
        Rim(place, LIST_LEFT, y, right, y + 30.f, IM_COL32(58, 48, 30, 255));
        Write(place, LIST_LEFT + 8.f, y + 7.f, TextSizes::trainingLabel, hovered ? IM_COL32_WHITE : CREAM, label);
        Triangle(place, right - 14.f, y + 15.f, open_section[section]);
        if (clicked) {
            open_section[section] = !open_section[section];
        }
        y += 34.f;
    }

    void TitleRows(const Place& place, float& y, const Snapshot& data, const bool account)
    {
        std::vector<const Track*> rows;
        for (const auto& track : data.titles) {
            if (track.account == account) {
                rows.push_back(&track);
            }
        }
        // the highest ranks first, as the game's list leads with them
        std::ranges::stable_sort(rows, [](const Track* a, const Track* b) { return a->rank > b->rank; });
        for (const auto track : rows) {
            const auto number = static_cast<uint32_t>(track->id);
            const bool showing = data.shown_title == number;
            ImGui::PushID(static_cast<int>(number) + 100);
            // the tick shows the title under your name, as the boxes of the game's list do
            if (track->rank) {
                ImGui::SetCursorScreenPos(place.At(LIST_LEFT + 7.f, y + 10.f));
                ImGui::PushFont(Fonts::Quest(), 17.f / 1.15f * place.k * Fonts::HudScale());
                bool ticked = showing;
                if (GwCheckBox::Draw("##shown", &ticked)) {
                    SetShownTitle(track->id, ticked);
                }
                if (ImGui::IsItemHovered()) {
                    Tip(showing ? "Stop showing this title" : "Show this title under your name");
                }
                ImGui::PopFont();
            }
            if (Row(place, y, LIST_LEFT + 30.f, Label(*track), track->Maxed() ? std::string("Max") : Value(*track), track->Fraction(), track->Maxed() ? BAR_DONE : BAR,
                    chosen_kind == Kind::Title && chosen == number, showing ? SHOWN : WHITE)) {
                chosen_kind = Kind::Title;
                chosen = number;
            }
            ImGui::PopID();
            y += 44.f;
        }
        if (rows.empty()) {
            Write(place, LIST_LEFT + 10.f, y + 4.f, 13.f * TextSizes::trainingDetail, MUTED, "No progress towards any yet.");
            y += 28.f;
        }
    }

    Count Total(const Count (&counts)[11])
    {
        Count total;
        for (const auto& count : counts) {
            total.has += count.has;
            total.of += count.of;
        }
        return total;
    }

    void DrawList(const Place& place, const Snapshot& data)
    {
        constexpr float TOP = 222.f;
        constexpr float BOTTOM = 782.f;
        const auto from = place.At(LIST_LEFT, TOP);
        const auto to = place.At(LIST_RIGHT, BOTTOM);
        ImGui::SetCursorScreenPos(from);
        if (ImGui::BeginChild("##training", {to.x - from.x, to.y - from.y}, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground)) {
            const auto start = ImGui::GetCursorScreenPos();
            auto inner = place;
            inner.draw_list = ImGui::GetWindowDrawList();
            inner.origin = {start.x - (LIST_LEFT - HeroFrame::LEFT) * place.k, start.y - (TOP - HeroFrame::TOP) * place.k};
            float y = TOP;

            Heading(inner, y, 0, "Faction");
            if (open_section[0]) {
                for (uint32_t i = 0; i < 4; i++) {
                    const auto& purse = data.purses[i];
                    ImGui::PushID(static_cast<int>(i));
                    if (Row(inner, y, LIST_LEFT + 6.f, FACTIONS[i].name, Grouped(purse.held) + " / " + Grouped(purse.most), purse.Fraction(), BAR, chosen_kind == Kind::Faction && chosen == i)) {
                        chosen_kind = Kind::Faction;
                        chosen = i;
                    }
                    ImGui::PopID();
                    y += 44.f;
                }
            }
            Heading(inner, y, 1, "Character titles");
            if (open_section[1]) {
                TitleRows(inner, y, data, false);
            }
            Heading(inner, y, 2, "Account titles");
            if (open_section[2]) {
                TitleRows(inner, y, data, true);
            }
            Heading(inner, y, 3, "Account");
            if (open_section[3]) {
                const struct {
                    Kind kind;
                    const char* name;
                    Count count;
                } unlocks[2] = {{Kind::Skills, "Skills unlocked", Total(data.skills)}, {Kind::Elites, "Elite skills unlocked", Total(data.elites)}};
                for (int i = 0; i < 2; i++) {
                    const auto& [kind, name, count] = unlocks[i];
                    ImGui::PushID(i + 40);
                    if (Row(inner, y, LIST_LEFT + 6.f, name, Grouped(count.has) + " / " + Grouped(count.of), count.Fraction(), BAR, chosen_kind == kind)) {
                        chosen_kind = kind;
                    }
                    ImGui::PopID();
                    y += 44.f;
                }
                ImGui::PushID(42);
                if (Row(inner, y, LIST_LEFT + 6.f, "Tournament", "", 0.f, BAR, chosen_kind == Kind::Tournament)) {
                    chosen_kind = Kind::Tournament;
                }
                ImGui::PopID();
                y += 44.f;
            }
            ImGui::SetCursorScreenPos(start);
            ImGui::Dummy({1.f, (y - TOP) * place.k});
        }
        ImGui::EndChild();
    }

    // ---- the right side: the chosen one, large ----

    constexpr float RING_Y = 372.f;
    constexpr float RING = 150.f;

    void Ring(const Place& place, const float fraction, const ImU32 colour)
    {
        const auto draw_list = place.draw_list;
        const auto centre = place.At(MIDDLE, RING_Y);
        const auto k = place.k;
        // a soft blue light behind, and the fine rays of Guild Wars 2's training wheel
        for (int i = 0; i < 14; i++) {
            draw_list->AddCircleFilled(centre, (RING + 70.f - static_cast<float>(i) * 4.f) * k, IM_COL32(70, 80, 190, 5), 96);
        }
        for (int i = 0; i < 180; i++) {
            const float angle = static_cast<float>(i) * 2.f * IM_PI / 180.f;
            const ImVec2 way{std::cos(angle), std::sin(angle)};
            draw_list->AddLine({centre.x + way.x * (RING + 9.f) * k, centre.y + way.y * (RING + 9.f) * k}, {centre.x + way.x * (RING + 54.f) * k, centre.y + way.y * (RING + 54.f) * k},
                               IM_COL32(236, 232, 200, 30), std::max(1.f, k));
        }
        draw_list->AddCircleFilled(centre, RING * k, IM_COL32(6, 8, 14, 215), 96);
        draw_list->AddCircle(centre, (RING - 5.f) * k, IM_COL32(70, 66, 50, 255), 96, 10.f * k);
        if (fraction > 0.f) {
            const float from = -IM_PI / 2.f;
            draw_list->PathArcTo(centre, (RING - 5.f) * k, from, from + 2.f * IM_PI * std::min(1.f, fraction), 128);
            draw_list->PathStroke(colour, 0, 10.f * k);
        }
    }

    void Head(const Place& place, const std::string& name, const std::string& figure)
    {
        Plate(place, BODY_LEFT, 104.f, BODY_RIGHT, 140.f, 190);
        const float figure_x = BODY_RIGHT - 12.f - WidthOf(place, 20.f * TextSizes::trainingDetail, figure);
        Write(place, figure_x, 112.f, 20.f * TextSizes::trainingDetail, WHITE, figure);
        place.draw_list->PushClipRect(place.At(BODY_LEFT, 104.f), place.At(figure_x - 10.f, 140.f), true);
        Write(place, BODY_LEFT + 12.f, 111.f, TextSizes::trainingTitle, WHITE, name);
        place.draw_list->PopClipRect();
    }

    // One of the three plates under the ring. True when clicked.
    bool Card(const Place& place, const int at, const char* art, const std::string& label, const std::string& value)
    {
        const float x = BODY_LEFT + 8.f + static_cast<float>(at) * 202.f;
        constexpr float Y = 626.f;
        ImGui::PushID(at + 60);
        const bool clicked = Hit(place, "##card", x, Y, x + 190.f, Y + 60.f);
        const bool hovered = art && ImGui::IsItemHovered();
        ImGui::PopID();
        Plate(place, x, Y, x + 190.f, Y + 60.f, hovered ? 220 : 160);
        const float text_x = x + (art ? 58.f : 12.f);
        if (art) {
            Image(place, Art(art), x + 8.f, Y + 9.f, 42.f);
        }
        place.draw_list->PushClipRect(place.At(x, Y), place.At(x + 186.f, Y + 60.f), true);
        Write(place, text_x, Y + 10.f, TextSizes::trainingLabel, CREAM, label);
        Write(place, text_x, Y + 32.f, 16.f * TextSizes::trainingDetail, WHITE, value);
        place.draw_list->PopClipRect();
        return clicked;
    }

    void DrawFaction(const Place& place, const Snapshot& data, const uint32_t which)
    {
        const auto& purse = data.purses[which];
        Head(place, std::string(FACTIONS[which].name) + " faction", Percent(purse.Fraction()));
        Ring(place, purse.Fraction(), BAR);
        Image(place, Art(FACTIONS[which].art), MIDDLE - 52.f, RING_Y - 108.f, 104.f);
        Centred(place, MIDDLE, RING_Y + 22.f, 30.f, WHITE, Grouped(purse.held) + " / " + Grouped(purse.most));
        Centred(place, MIDDLE, RING_Y + 66.f, TextSizes::trainingLabel, MUTED, "held, out of the most you can hold");
        Centred(place, MIDDLE, 588.f, 15.f * TextSizes::trainingDetail, CREAM, Grouped(purse.earned) + " earned in all");
        int at = 0;
        for (uint32_t i = 0; i < 4; i++) {
            if (i == which) {
                continue;
            }
            if (Card(place, at++, FACTIONS[i].art, FACTIONS[i].name, Grouped(data.purses[i].held))) {
                chosen = i;
            }
        }
    }

    void DrawTitle(const Place& place, const Snapshot& data, const Track& track)
    {
        const auto name = NameOf(track.name_id);
        Head(place, name, Percent(track.Fraction()));
        Ring(place, track.Fraction(), track.Maxed() ? BAR_DONE : BAR);
        if (track.rank) {
            Centred(place, MIDDLE, RING_Y - 104.f, 16.f * TextSizes::trainingDetail, MUTED, "Rank");
            Centred(place, MIDDLE, RING_Y - 84.f, 58.f * TextSizes::trainingDetail, GOLD, std::to_string(track.rank));
        }
        const auto figure = track.Maxed()       ? Value(track)
                            : track.percentage ? Value(track) + " / " + Percent(static_cast<float>(track.next) / 1000.f)
                                               : Grouped(track.points) + " / " + Grouped(track.next);
        Centred(place, MIDDLE, RING_Y + 8.f, 28.f * TextSizes::trainingDetail, WHITE, figure);
        const auto tier = track.rank ? Decoded(track.tier) : std::string("No rank yet");
        Centred(place, MIDDLE, RING_Y + 52.f, 15.f * TextSizes::trainingDetail, CREAM, tier);
        Centred(place, MIDDLE, RING_Y + 76.f, 13.f * TextSizes::trainingDetail, MUTED, track.Maxed() ? std::string("the highest rank") : std::format("to rank {}", track.rank + 1));
        Centred(place, MIDDLE, 588.f, 15.f * TextSizes::trainingDetail, CREAM, Decoded(track.line));

        Card(place, 0, nullptr, "Rank", track.ranks ? std::format("{} of {}", track.rank, track.ranks) : std::to_string(track.rank));
        Card(place, 1, nullptr, "Points", Value(track));
        Card(place, 2, nullptr, "Still to go", track.Maxed()      ? std::string("Nothing")
                                              : track.percentage ? Percent(static_cast<float>(track.next - std::min(track.next, track.points)) / 1000.f)
                                                                 : Grouped(track.next - std::min(track.next, track.points)));

        const bool showing = data.shown_title == static_cast<uint32_t>(track.id);
        if (Button(place, "##show", MIDDLE - 120.f, 704.f, 240.f, 36.f, showing ? "Stop showing this title" : "Show this title", showing, track.rank > 0)) {
            SetShownTitle(track.id, !showing);
        }
    }

    void DrawUnlocks(const Place& place, const Count (&counts)[11], const char* name)
    {
        const auto total = Total(counts);
        Head(place, name, Percent(total.Fraction()));
        Ring(place, total.Fraction(), BAR);
        Centred(place, MIDDLE, RING_Y - 34.f, 34.f * TextSizes::trainingDetail, WHITE, Grouped(total.has) + " / " + Grouped(total.of));
        Centred(place, MIDDLE, RING_Y + 14.f, TextSizes::trainingLabel, MUTED, "unlocked on this account");
        for (int i = 1; i <= 11; i++) {
            const auto profession = i % 11; // the professions, then what is common to all
            const auto& count = counts[profession];
            const int row = (i - 1) % 6;
            const int column = (i - 1) / 6;
            const float x = BODY_LEFT + 8.f + static_cast<float>(column) * 305.f;
            const float y = 588.f + static_cast<float>(row) * 32.f;
            Write(place, x, y, 13.f * TextSizes::trainingDetail, CREAM, PROFESSIONS[profession]);
            const auto figure = Grouped(count.has) + " / " + Grouped(count.of);
            Write(place, x + 290.f - WidthOf(place, TextSizes::trainingNumber, figure), y + 1.f, TextSizes::trainingNumber, MUTED, figure);
            Bar(place, x, y + 20.f, x + 290.f, y + 25.f, count.Fraction(), count.has >= count.of && count.of ? BAR_DONE : BAR);
        }
    }

    void DrawTournament(const Place& place)
    {
        Head(place, "Tournament", "");
        Plate(place, BODY_LEFT, 150.f, BODY_RIGHT, 300.f, 150);
        Write(place, BODY_LEFT + 14.f, 164.f, TextSizes::trainingLabel, CREAM, "Tournament reward points and the account name for competitive play");
        Write(place, BODY_LEFT + 14.f, 186.f, TextSizes::trainingLabel, CREAM, "are kept in the game's own Hero window.");
        if (Button(place, "##game_window", BODY_LEFT + 14.f, 232.f, 260.f, 36.f, "Open the game's Hero window")) {
            InventoryWindow::Instance().ShowGameHeroWindow();
        }
    }

    void DrawBody(const Place& place, const Snapshot& data)
    {
        if (chosen_kind == Kind::Title) {
            const auto track = std::ranges::find(data.titles, static_cast<TitleID>(chosen), &Track::id);
            if (track != data.titles.end()) {
                DrawTitle(place, data, *track);
                return;
            }
            chosen_kind = Kind::Faction;
            chosen = 0;
        }
        switch (chosen_kind) {
            case Kind::Skills: DrawUnlocks(place, data.skills, "Skills unlocked"); break;
            case Kind::Elites: DrawUnlocks(place, data.elites, "Elite skills unlocked"); break;
            case Kind::Tournament: DrawTournament(place); break;
            default: DrawFaction(place, data, chosen < 4 ? chosen : 0); break;
        }
    }

    // ---- reading it, on the game's thread ----

    void ReadTitles(const GW::WorldContext& world, std::vector<Track>& titles)
    {
        static std::set<uint32_t> told; // each title's flags are written to the log once
        for (uint32_t number = 0; number <= static_cast<uint32_t>(TitleID::Codex); number++) {
            const auto id = static_cast<TitleID>(number);
            if (id == TitleID::Deprecated_SkillHunter || id == TitleID::Deprecated_TreasureHunter || id == TitleID::Deprecated_Wisdom) {
                continue;
            }
            const auto title = GW::PlayerMgr::GetTitleTrack(id);
            const auto data = GW::PlayerMgr::GetTitleData(id);
            if (!title || !data) {
                continue;
            }
            Track track;
            track.id = id;
            track.name_id = data->name_id;
            track.points = title->current_points;
            track.next = title->points_needed_next_rank;
            track.ranks = title->max_title_rank;
            track.percentage = title->is_percentage_based();
            // the game marks a character's own titles with the lowest bit
            track.account = (data->title_flags & 1) == 0;
            if (title->current_title_tier_index < world.title_tiers.size()) {
                const auto& tier = world.title_tiers[title->current_title_tier_index];
                if (tier.tier_number && tier.tier_number <= title->max_title_rank && tier.tier_name_enc) {
                    track.rank = tier.tier_number;
                    track.tier = tier.tier_name_enc;
                }
            }
            if (!track.points && !track.rank) {
                continue;
            }
            track.line = ProgressLine(*title, track.percentage);
            if (told.insert(number).second) {
                Log::Log("training page: title %u flags %x props %x rank %u of %u, %u points, next at %u", number, data->title_flags, title->props, track.rank, track.ranks, track.points, track.next);
            }
            titles.push_back(std::move(track));
        }
    }

    // What the account can unlock is every player skill but the PvP versions and the PvE-only ones
    void ReadUnlocks(Snapshot& data)
    {
        const auto count = GW::SkillbarMgr::GetSkillCount();
        for (uint32_t id = 1; id < count; id++) {
            const auto skill_id = static_cast<GW::Constants::SkillID>(id);
            const auto skill = GW::SkillbarMgr::GetSkillConstantData(skill_id);
            if (!skill || !skill->IsPlayable() || skill->IsPvP() || skill->IsPvE() || !skill->name || !skill->icon_file_id) {
                continue;
            }
            const auto profession = static_cast<uint32_t>(skill->profession);
            if (profession >= 11) {
                continue;
            }
            const bool has = GW::SkillbarMgr::GetIsSkillUnlocked(skill_id);
            data.skills[profession].of++;
            data.skills[profession].has += has;
            if (skill->IsElite()) {
                data.elites[profession].of++;
                data.elites[profession].has += has;
            }
        }
    }
} // namespace

void TrainingPage::Init()
{
    Settings::Register("Training Page", &options);
    CompanionWindow::RegisterPage("Training Page", ICON_FA_GEM, "Factions and titles, in the Hero window", [this] { DrawSettings(); }, 17.7f);
}

const WindowLook& TrainingPage::Look() const { return options.look; }

bool TrainingPage::Enabled() const { return options.replace; }

void TrainingPage::Update(float)
{
    static ULONGLONG read_at = 0;
    const auto now = GetTickCount64();
    if (now - drawn_at.load() > 1000 || now - read_at < 250) {
        return;
    }
    read_at = now;
    const auto world = GW::GetWorldContext();
    const auto me = GW::Agents::GetControlledCharacter();
    if (!world || !me) {
        return;
    }
    Snapshot data;
    data.ready = true;
    const auto name = GW::PlayerMgr::GetPlayerName();
    data.name = name ? name : L"";
    data.primary = static_cast<uint32_t>(me->primary);
    data.secondary = static_cast<uint32_t>(me->secondary);
    data.level = world->level;
    data.skill_points = world->current_skill_points;
    data.experience = world->experience;
    data.purses[0] = {world->current_balth, world->max_balth, world->total_earned_balth};
    data.purses[1] = {world->current_kurzick, world->max_kurzick, world->total_earned_kurzick};
    data.purses[2] = {world->current_luxon, world->max_luxon, world->total_earned_luxon};
    data.purses[3] = {world->current_imperial, world->max_imperial, world->total_earned_imperial};
    ReadTitles(*world, data.titles);
    data.shown_title = static_cast<uint32_t>(GW::PlayerMgr::GetActiveTitleId());
    ReadUnlocks(data);
    std::scoped_lock lock(snapshot_mutex);
    snapshot = std::move(data);
}

void TrainingPage::DrawContent(const HeroFrame::Place& place)
{
    drawn_at.store(GetTickCount64());
    Snapshot data;
    {
        std::scoped_lock lock(snapshot_mutex);
        data = snapshot;
    }
    if (!data.ready) {
        return;
    }
    PushStyle(place.k);
    if (Region("##training_list", place, LIST_LEFT - 4.f, 102.f, LIST_RIGHT + 4.f, 786.f, false)) {
        auto here = place;
        here.draw_list = ImGui::GetWindowDrawList();
        DrawHead(here, data);
        DrawList(here, data);
    }
    ImGui::End();
    if (Region("##training_body", place, BODY_LEFT - 3.f, 102.f, BODY_RIGHT + 4.f, 786.f, false)) {
        auto here = place;
        here.draw_list = ImGui::GetWindowDrawList();
        DrawBody(here, data);
    }
    ImGui::End();
    PopStyle();
}

void TrainingPage::DrawSettings()
{
    using namespace GwUi;
    BeginCard("Training page", ICON_FA_GEM);
    Toggle("Open the Hero window's Training page with the Hero window's key (H)", &options.replace,
           "Level, skill points and experience, with your factions, titles and what the account has unlocked. A title's tick box shows it under your name. Turn off to get the game's window back.");
    EndCard();
    WindowLooks::Card("Training page: look", options.look, &InventoryWindow::WindowSize(), 0.7f, 1.6f, "The Hero window's size, shared by all its pages so that it stays put when you turn them.");
}
