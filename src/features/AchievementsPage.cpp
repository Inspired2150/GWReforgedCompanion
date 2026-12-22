#include "../core/Common.h"
#include "../core/Fonts.h"
#include "../core/HallOfMonuments.h"
#include "../core/Textures.h"
#include "../ui/TextSizes.h"
#include "AchievementsPage.h"
#include "HeroWidgets.h"
#include "WorldCompletion.h"

namespace {
    using namespace HeroWidgets;
    namespace Hall = HallOfMonuments;
    constexpr ImU32 green = IM_COL32(167, 224, 120, 255);
    struct Section {
        const char* name;
        const char* art;
        const char* introduction;
    };
    constexpr Section sections[] = {
        {"Honor", "gw1/attributes/banner_16.png", "Display titles and victories at Honor. Finish a campaign for your first Hero statue. Honor needs no tapestry."},
        {"Devotion", "gw1/attributes/banner_13.png", "Dedicate undedicated miniatures from your bags. Each kind counts once. The Hall reports totals by rarity only."},
        {"Fellowship", "gw1/attributes/banner_23.png", "Bring heroes in upgraded armor and your own evolved level 20 pet. Add their statues at Fellowship."},
        {"Valor", "gw1/attributes/banner_20.png", "Bring a Destroyer, Tormented or Oppressor's weapon. Dedicating it customizes it for this character."},
        {"Resilience", "gw1/attributes/banner_18.png", "Wear four matching prestige pieces at Resilience. You can leave off the headpiece."}
    };
    static_assert(std::size(sections) == Hall::Count);

    float Wrapped(const Place& p, float x, float y, float width, float size, ImU32 color, const char* text)
    {
        const auto font = Fonts::Quest();
        const float pixels = size * p.k * Fonts::HudScale() / 1.15f;
        const auto pos = p.At(x, y);
        const float wrap = width * p.k;
        p.draw_list->AddText(font, pixels, {pos.x + 1, pos.y + 1}, IM_COL32_BLACK, text, nullptr, wrap);
        p.draw_list->AddText(font, pixels, pos, color, text, nullptr, wrap);
        return font->CalcTextSizeA(pixels, FLT_MAX, wrap, text).y / p.k;
    }

    void Right(const Place& p, float x, float y, float size, ImU32 color, const std::string& value)
    {
        Write(p, x - WidthOf(p, size, value), y, size, color, value);
    }

    void Bar(const Place& p, float x, float y, float width, unsigned value, unsigned maximum)
    {
        Fill(p, x, y, x + width, y + 6, IM_COL32(0, 0, 0, 205));
        if (value) {
            const float edge = x + width * static_cast<float>(std::min(value, maximum)) / maximum;
            Fill(p, x, y + 1, edge, y + 5, value >= maximum ? green : IM_COL32(224, 167, 52, 255));
            Fill(p, x, y + 1, edge, y + 2, IM_COL32(255, 249, 183, 216));
        }
    }

    void DrawRows(const Place& p, const Hall::Stats& stats, Hall::Monument section, bool collection, bool missing)
    {
        // Only reformat the list when a new snapshot, filter or section is selected.
        static std::vector<Hall::Goal> rows;
        static Hall::Stats previous;
        static int previous_view = -1;
        const int view = section + (collection ? 10 : 0) + (missing ? 20 : 0);
        if (previous_view != view || previous.ready != stats.ready || previous.titles != stats.titles ||
            previous.weapons != stats.weapons || previous.companions != stats.companions ||
            previous.armor != stats.armor || previous.minis != stats.minis) {
            rows = collection ? Hall::Collection(stats, section) : Hall::Goals(stats, section);
            if (missing)
                std::erase_if(rows, [](const auto& goal) { return goal.Complete(); });
            previous = stats;
            previous_view = view;
        }
        const float size = TextSizes::achievementText;
        const auto start = p.At(452, 304), end = p.At(1074, 773);
        ImGui::SetCursorScreenPos(start);
        ImGui::PushID(view);
        if (ImGui::BeginChild("##objectives", {end.x - start.x, end.y - start.y}, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground)) {
            const auto top = ImGui::GetCursorScreenPos();
            Place q{ImGui::GetWindowDrawList(), top, p.k};
            float y = HeroFrame::TOP;
            if (rows.empty())
                Write(q, 96, y + 18, size, green, "All goals in this view are complete.");
            for (const auto& goal : rows) {
                const bool done = stats.ready && goal.target && goal.Complete();
                const auto color = done ? green : CREAM;
                const auto font = Fonts::Quest();
                const float pixels = size * p.k * Fonts::HudScale() / 1.15f;
                const auto lines = font->CalcTextSizeA(pixels, FLT_MAX, 562.f * p.k, goal.how).y / p.k;
                const float height = 28.f + size + lines;
                if (q.At(80, y).y <= end.y && q.At(80, y + height).y >= start.y) {
                    Fill(q, 80, y, 688, y + height - 3, done ? IM_COL32(38, 66, 39, 130) : IM_COL32(0, 0, 0, 115));
                    Fill(q, 80, y, 83, y + height - 3, done ? green : IM_COL32(175, 147, 84, 125));
                    Write(q, 95, y + 8, size + 1, color, goal.name);
                    if (stats.ready) {
                        auto status = !goal.target ? std::format("{} dedicated", goal.progress)
                                    : done ? std::string("Complete") : goal.target == 1 ? std::string("Missing")
                                    : std::format("{} / {}", goal.progress, goal.target);
                        if (section == Hall::Honor && goal.name == "Account link credit")
                            status = "Assumed";
                        Right(q, goal.points ? 595.f : 673.f, y + 9, size - 1, color, status);
                    }
                    if (goal.points)
                        Right(q, 673, y + 9, size, GOLD, std::format("+{} pt{}", goal.points, goal.points == 1 ? "" : "s"));
                    Wrapped(q, 95, y + 16 + size, 562, size, IM_COL32(212, 209, 195, 255), goal.how);
                }
                y += height;
            }
            ImGui::Dummy({1.f, (y - HeroFrame::TOP) * p.k});
        }
        ImGui::EndChild();
        ImGui::PopID();
    }

    void Draw(Place p)
    {
        static auto selected = Hall::Honor;
        static bool collection = false, missing = false;
        const bool enabled = WorldCompletion::HallEnabled();
        const auto stats = enabled ? Hall::Get() : Hall::Stats{};
        const auto size = TextSizes::achievementText;
        p.draw_list = ImGui::GetWindowDrawList();
        Plate(p, 165, 109, 1078, 177, 175);
        if (const auto art = Textures::FromAsset("gw2/completion/world_medal.png"); art && *art)
            p.draw_list->AddImage(*art, p.At(171, 111), p.At(235, 175));
        Write(p, 245, 117, 24, GOLD, "Hall of Monuments");
        const auto check = !enabled ? "Guide only" : stats.loading ? "Checking account progress..."
            : stats.failed ? (stats.ready ? "Refresh failed. Last checked at " + stats.checked_at : "Refresh failed")
            : stats.ready ? (stats.unchanged ? "No changes as of " : "Account progress updated at ") + stats.checked_at
            : std::string("Waiting for account progress...");
        Write(p, 245, 150, 16, stats.failed ? GOLD : CREAM, check);
        Right(p, 924, 123, 23, GOLD, stats.ready ? std::format("{} / 50", stats.total) : "-- / 50");
        Bar(p, 464, 139, 359, stats.total, 50);
        if (Button(p, "##refresh", 944, 127, 120, 31, stats.loading ? "Loading..." : "Refresh", false, enabled && !stats.loading))
            Hall::Refresh();
        if (ImGui::IsItemHovered())
            Tip("Check the latest score from hom.guildwars2.com.\nNew dedications appear after you leave your character.\nCompanion checks again when you return.");

        for (int i = 0; i < Hall::Count; ++i) {
            const auto& item = sections[i];
            const float y = 188.f + i * 87.f;
            if (Hit(p, item.name, 165, y, 434, y + 82))
                selected = static_cast<Hall::Monument>(i);
            const bool hot = ImGui::IsItemHovered();
            Plate(p, 165, y, 434, y + 82);
            if (const auto art = Textures::FromAsset(item.art); art && *art)
                p.draw_list->AddImage(*art, p.At(166, y + 1), p.At(433, y + 81), {0, 0}, {0.89f, 1});
            p.draw_list->AddRectFilledMultiColor(p.At(166, y + 1), p.At(433, y + 81), IM_COL32(0,0,0,35), IM_COL32(0,0,0,230),
                                                 IM_COL32(0,0,0,248), IM_COL32(0,0,0,120));
            if (hot || i == selected)
                Rim(p, 165, y, 434, y + 82, i == selected ? GOLD : CREAM, 2);
            Right(p, 419, y + 12, 21, i == selected ? GOLD : WHITE, item.name);
            Right(p, 419, y + 39, size, CREAM, stats.ready ? std::format("{} / {}", stats.points[i], stats.maximum[i]) : "--");
            Bar(p, 178, y + 67, 241, stats.points[i], stats.maximum[i]);
        }
        Plate(p, 165, 627, 434, 776);
        Write(p, 178, 637, 18, GOLD, "Visiting the Hall");
        Wrapped(p, 178, 665, 243, 16, CREAM, "Enter from the Eye of the North. Place a Monumental Tapestry at each monument except Honor.");
        Plate(p, 446, 188, 1078, 776);
        Write(p, 461, 196, 22, GOLD, sections[selected].name);
        if (Button(p, "##goals", 621, 193, 128, 29, "Point goals", !collection))
            collection = false;
        if (Button(p, "##collection", 753, 193, 136, 29, "Collection", collection))
            collection = true;
        const bool filterable = stats.ready && !(collection && selected == Hall::Devotion);
        if (Button(p, "##missing", 902, 193, 162, 29, "Missing only", missing && filterable, filterable))
            missing = !missing;
        const char* intro = !enabled ? "Guide only. Enable Hall of Monuments under World Completion to load account progress."
                          : stats.failed ? (stats.ready ? "Refresh failed. Showing the previous score. Try Refresh again." : "Account progress unavailable. Try Refresh to load your score.")
                          : !stats.ready ? "Reading account progress from the Hall of Monuments..."
                          : sections[selected].introduction;
        Wrapped(p, 463, 234, 594, size, CREAM, intro);
        DrawRows(p, stats, selected, collection, missing && filterable);
    }
}

void AchievementsPage::DrawContent(const HeroFrame::Place& place)
{
    HeroWidgets::PushStyle(place.k);
    if (HeroWidgets::Region("##achievements", place, 158, 101, 1085, 788, false))
        Draw(place);
    ImGui::End();
    HeroWidgets::PopStyle();
}
