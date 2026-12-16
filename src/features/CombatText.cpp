#include "../core/Common.h"

#include <GWCA/GameEntities/Agent.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/UIMgr.h>

#include "../core/Fonts.h"
#include "../core/Settings.h"
#include "../core/WorldView.h"
#include "../ui/CompanionWindow.h"
#include "../ui/GwUi.h"
#include "CombatText.h"

namespace {
    CombatText::Options options;

    struct Number {
        int amount;
        bool self;
        float x, y, z;
        ULONGLONG start;
        float lane;
    };

    GW::HookEntry entry;
    std::mutex mutex;
    std::vector<Number> numbers;
    // The game thread can check that a replacement is drawable before suppressing the original.
    WorldView::Projection last_view{};
    ULONGLONG last_frame = 0;

    bool Anchor(const WorldView::Projection& view, const Number& number, ImVec2& at)
    {
        if (view.Project(number.x, number.y, number.z, at) && at.x >= 0 && at.x <= view.display.x && at.y >= 0 && at.y <= view.display.y) {
            return true;
        }
        if (!number.self) {
            return false;
        }
        // The character can be behind the camera when zoomed into first person.
        at = {view.display.x * .5f, view.display.y * .53f};
        return true;
    }

    void OnNumber(GW::HookStatus* status, GW::UI::UIMessage message, void* data, void*)
    {
        if (message == GW::UI::UIMessage::kMapLoaded) {
            std::scoped_lock lock(mutex);
            numbers.clear();
            last_view.ok = false;
            return;
        }
        if (!data || status->blocked) {
            return;
        }
        const auto& packet = *static_cast<const GW::UI::UIPacket::kAgentOverheadNumber*>(data);
        // Kind 0 is signed health change. Leave energy, XP, faction and text events to the game.
        if (packet.h0004 != 0 || !packet.agent_id || GW::UI::GetIsWorldMapShowing()) {
            return;
        }
        const bool self = packet.agent_id == GW::Agents::GetControlledCharacterId();
        if (!(self ? options.incoming : options.outgoing) || (packet.amount > 0 && !options.healing)) {
            return;
        }
        const auto agent = GW::Agents::GetAgentByID(packet.agent_id);
        if (!agent || !agent->GetIsLivingType()) {
            return;
        }
        const float height = agent->height1 > 10.f && agent->height1 < 500.f ? agent->height1 : 100.f;
        std::scoped_lock lock(mutex);
        const auto now = GetTickCount64();
        Number number{packet.amount, self, agent->x, agent->y, agent->z - height * (self ? .65f : 1.f), now, 0.f};
        ImVec2 at;
        if (!last_view.ok || now - last_frame > 250 || !Anchor(last_view, number, at) || numbers.size() >= 96) {
            return;
        }
        // Spread bursts across the impact point, including hits on tightly packed foes.
        const float spacing = last_view.display.y / 1080.f * options.size;
        constexpr float lanes[] = {0, 1, -1, 2, -2};
        for (const float lane : lanes) {
            number.lane = lane;
            const bool busy = std::ranges::any_of(numbers, [&](const Number& other) {
                if (other.self != self || (self && (other.amount > 0) != (number.amount > 0)) || now - other.start > 300) {
                    return false;
                }
                ImVec2 pos;
                return Anchor(last_view, other, pos) && std::abs(pos.y - at.y) < 34.f * spacing &&
                       std::abs(pos.x - at.x + (other.lane - lane) * 55.f * spacing) < 52.f * spacing;
            });
            if (!busy) {
                break;
            }
        }
        numbers.push_back(number);
        status->blocked = true;
    }

    void Paint(ImDrawList* list, const Number& number, ImVec2 at, float t, float scale)
    {
        const bool heal = number.amount > 0;
        const bool hurt = number.self && !heal;
        const auto amount = std::abs(static_cast<int64_t>(number.amount));
        const auto text = heal ? std::format("+{}", amount) : std::to_string(amount);
        const float fade = std::clamp((1.f - t) / .32f, 0.f, 1.f);
        const float rise = t * (2.f - t);
        const float pulse = std::max(0.f, 1.f - t * 5.f);
        const float size = (amount == 0 ? 17.f : heal ? 21.f : 24.f) * scale * (1.f + .34f * pulse * pulse);
        const int alpha = static_cast<int>(255.f * fade);
        const auto ink = heal ? IM_COL32(105, 255, 116, alpha) : hurt ? IM_COL32(255, 76, 57, alpha) : IM_COL32(255, 249, 229, alpha);
        const auto font = Fonts::QuestBold();
        const auto extent = font->CalcTextSizeA(size, FLT_MAX, 0.f, text.c_str());
        at.x += (number.lane * (55.f + 10.f * rise) + (hurt ? -45.f : number.self ? 45.f : 0.f)) * scale;
        at.y += (hurt ? 76.f * rise : -22.f - 92.f * rise) * scale;
        const ImVec2 top{std::round(at.x - extent.x * .5f), std::round(at.y - extent.y * .5f)};
        const float stroke = std::max(1.f, std::round(scale * 1.15f));
        list->AddText(font, size, {top.x + stroke, top.y + 2.f * stroke}, IM_COL32(0, 0, 0, alpha / 2), text.c_str());
        for (const auto offset : {ImVec2{-stroke, 0}, ImVec2{stroke, 0}, ImVec2{0, -stroke}, ImVec2{0, stroke}}) {
            list->AddText(font, size, {top.x + offset.x, top.y + offset.y}, IM_COL32(24, 9, 6, alpha * 3 / 4), text.c_str());
        }
        list->AddText(font, size, top, ink, text.c_str());
    }

    void DrawPage()
    {
        using namespace GwUi;
        BeginCard("Floating numbers", ICON_FA_FONT);
        Toggle("Outgoing", &options.outgoing, "Show hits and heals above their recipients.");
        Toggle("Incoming", &options.incoming, "Damage falls to your left. Healing rises to your right.");
        Toggle("Healing", &options.healing, "Use green numbers for healing in the enabled directions.");
        SliderFloat("Size", &options.size, .65f, 1.8f, "%.2f");
        SliderFloat("Time on screen", &options.lifetime, .6f, 2.5f, "%.2f s");
        Note("Switch a category off to use the game's own numbers. Misses, blocks, energy and experience keep their original display.");
        EndCard();
    }
}

void CombatText::Init()
{
    Settings::Register(Name(), &options);
    CompanionWindow::RegisterPage(Name(), Icon(), "Incoming and outgoing damage and healing", DrawPage, 13.5f);
    using Message = GW::UI::UIMessage;
    for (const auto message : {Message::kAgentOverheadNumber, Message::kAgentOverheadFloat, Message::kMapLoaded}) {
        GW::UI::RegisterUIMessageCallback(&entry, message, OnNumber, -0x8000);
    }
}

void CombatText::Draw(IDirect3DDevice9*)
{
    const auto view = WorldView::MakeProjection();
    std::vector<Number> active;
    ULONGLONG now;
    const float duration = 1000.f * options.lifetime;
    {
        std::scoped_lock lock(mutex);
        now = GetTickCount64();
        last_frame = now;
        last_view = view;
        std::erase_if(numbers, [&](const Number& hit) { return static_cast<float>(now - hit.start) >= duration; });
        if (!view.ok || numbers.empty()) {
            return;
        }
        active = numbers;
    }
    for (const auto& number : active) {
        ImVec2 at;
        if (Anchor(view, number, at)) {
            Paint(ImGui::GetBackgroundDrawList(), number, at, static_cast<float>(now - number.start) / duration, view.display.y / 1080.f * options.size);
        }
    }
}

void CombatText::Shutdown()
{
    GW::UI::RemoveUIMessageCallback(&entry);
    std::scoped_lock lock(mutex);
    numbers.clear();
    last_view.ok = false;
}
