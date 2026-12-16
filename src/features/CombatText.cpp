#include "../core/Common.h"

#include <GWCA/GameEntities/Agent.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/StoCMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Packets/StoC.h>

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
        ImVec2 impact;
        bool critical;

        bool Stationary() const { return self || amount > 0; }
        float Lifetime() const { return options.lifetime * (Stationary() ? 600.f : 1000.f); }
    };

    GW::HookEntry entry, before_hit, after_hit;
    using Modifier = GW::Packet::StoC::GenericModifier;
    // The health number itself has no crit flag. Only match the number emitted while
    // processing this very hit, so concurrent attacks on the same target stay distinct.
    thread_local uint32_t critical_target = 0;

    void BeforeHit(GW::HookStatus*, const Modifier* hit)
    {
        critical_target = hit->type == GW::Packet::StoC::GenericValueID::critical && hit->value < 0.f ? hit->target_id : 0;
    }

    void AfterHit(GW::HookStatus*, const Modifier*)
    {
        critical_target = 0;
    }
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
        const bool crit = packet.amount < 0 && packet.agent_id == critical_target && options.critical;
        Number number{packet.amount, self, agent->x, agent->y, agent->z - height * (self ? .65f : 1.f), now, 0.f, {}, crit};
        ImVec2 at;
        if (!last_view.ok || now - last_frame > 250 || !Anchor(last_view, number, at) || numbers.size() >= 96) {
            return;
        }
        number.impact = at;
        // Spread bursts across the impact point, including hits on tightly packed foes.
        const float spacing = last_view.display.y / 1080.f * options.size;
        constexpr float lanes[] = {0, 1, -1, 2, -2};
        for (const float lane : lanes) {
            number.lane = lane;
            const bool busy = std::ranges::any_of(numbers, [&](const Number& other) {
                if (other.self != self || (other.amount > 0) != (number.amount > 0) ||
                    static_cast<float>(now - other.start) > (other.Stationary() ? other.Lifetime() * .8f : 300.f)) {
                    return false;
                }
                ImVec2 pos = other.impact;
                return (other.Stationary() || Anchor(last_view, other, pos)) && std::abs(pos.y - at.y) < 34.f * spacing &&
                       std::abs(pos.x - at.x + (other.lane - lane) * 55.f * spacing) < 52.f * spacing;
            });
            if (!busy) {
                break;
            }
        }
        numbers.push_back(number);
        status->blocked = true;
    }

    // Uneven ink spikes around a solid centre, sized to the digits rather than the hit amount.
    void CriticalBurst(ImDrawList* list, ImVec2 centre, float size, int alpha)
    {
        static constexpr ImVec2 tips[] = {
            {-.68f,-.21f}, {-.39f,-.22f}, {-.62f,-.65f}, {-.22f,-.36f}, {-.12f,-.49f},
            {-.08f,-.95f}, {.05f,-.44f}, {.24f,-.37f}, {.62f,-.73f}, {.38f,-.23f},
            {.53f,-.17f}, {.43f,-.04f}, {.88f,.11f}, {.38f,.16f}, {.53f,.44f},
            {.22f,.34f}, {.28f,.61f}, {.04f,.42f}, {-.21f,.54f}, {-.2f,.37f},
            {-.59f,.61f}, {-.42f,.22f}, {-.79f,.24f}, {-.44f,.04f}
        };
        const float radius = size * .96f;
        const auto point = [&](ImVec2 p) { return ImVec2{centre.x + p.x * radius, centre.y + p.y * radius}; };
        const auto rim = IM_COL32(105, 13, 5, alpha);
        const auto red = IM_COL32(191, 40, 13, alpha);
        const auto uv = list->_Data->TexUvWhitePixel;
        constexpr int count = static_cast<int>(std::size(tips));
        list->PrimReserve(count * 3, count + 1);
        const auto base = list->_VtxCurrentIdx;
        list->PrimWriteVtx(centre, uv, IM_COL32(245, 58, 12, alpha));
        for (int i = 0; i < count; ++i) {
            list->PrimWriteVtx(point(tips[i]), uv, i % 2 ? red : rim);
            list->PrimWriteIdx(static_cast<ImDrawIdx>(base));
            list->PrimWriteIdx(static_cast<ImDrawIdx>(base + 1 + i));
            list->PrimWriteIdx(static_cast<ImDrawIdx>(base + 1 + (i + 1) % count));
        }
        for (const auto p : {ImVec2{-.48f,-.49f}, ImVec2{.31f,-.58f}, ImVec2{.61f,.23f}, ImVec2{-.63f,.36f}}) {
            list->AddCircleFilled(point(p), size * .034f, red, 6);
        }
    }

    void Paint(ImDrawList* list, const Number& number, ImVec2 at, float t, float scale)
    {
        const bool heal = number.amount > 0;
        const bool hurt = number.self && !heal;
        const auto amount = std::abs(static_cast<int64_t>(number.amount));
        const auto text = std::to_string(amount);
        const float fade = std::clamp((1.f - t) / .32f, 0.f, 1.f);
        const float rise = number.Stationary() ? 0.f : t * (2.f - t);
        const float pulse = std::max(0.f, 1.f - t * 5.f);
        const float size = (number.critical ? 31.f : amount == 0 ? 17.f : heal ? 21.f : 24.f) * scale * (1.f + .34f * pulse * pulse);
        const int alpha = static_cast<int>(255.f * fade);
        const int flash = static_cast<int>(105.f * pulse);
        const auto ink = number.critical ? IM_COL32(255, 255, 255, alpha) : heal ? IM_COL32(77 + flash, 245, 89 + flash, alpha)
                         : hurt ? IM_COL32(255, 55 + flash, 39 + flash, alpha) : IM_COL32(255, 249, 229, alpha);
        const auto font = number.critical ? Fonts::Quest() : Fonts::QuestBold();
        const auto extent = font->CalcTextSizeA(size, FLT_MAX, 0.f, text.c_str());
        at.x += number.lane * (55.f + 10.f * rise) * scale;
        at.y += (hurt ? 28.f : -22.f - 92.f * rise) * scale;
        if (number.critical) {
            CriticalBurst(list, at, size, alpha);
        }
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
        Toggle("Incoming", &options.incoming, "Damage flashes below your character and healing above.");
        Toggle("Healing", &options.healing, "Use green numbers for healing in the enabled directions.");
        Toggle("Critical hits", &options.critical, "Show a red burst behind hits the game marks as critical.");
        SliderFloat("Size", &options.size, .65f, 1.8f, "%.2f");
        SliderFloat("Time on screen", &options.lifetime, .6f, 2.5f, "%.2f s");
        Note("Switch a category off to use the game's own numbers. Misses, blocks, energy and experience keep their original display.");
        EndCard();
    }
}

void CombatText::Init()
{
    Settings::Register(Name(), &options);
    GW::StoC::RegisterPacketCallback<Modifier>(&before_hit, BeforeHit, -0x8000);
    GW::StoC::RegisterPacketCallback<Modifier>(&after_hit, AfterHit, 0x8000);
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
    {
        std::scoped_lock lock(mutex);
        now = GetTickCount64();
        last_frame = now;
        last_view = view;
        std::erase_if(numbers, [now](const Number& hit) { return static_cast<float>(now - hit.start) >= hit.Lifetime(); });
        if (!view.ok || numbers.empty()) {
            return;
        }
        active = numbers;
    }
    for (const auto& number : active) {
        ImVec2 at = number.impact;
        if (number.Stationary() || Anchor(view, number, at)) {
            Paint(ImGui::GetBackgroundDrawList(), number, at, static_cast<float>(now - number.start) / number.Lifetime(), view.display.y / 1080.f * options.size);
        }
    }
}

void CombatText::Shutdown()
{
    GW::UI::RemoveUIMessageCallback(&entry);
    GW::StoC::RemoveCallbacks(&before_hit);
    GW::StoC::RemoveCallbacks(&after_hit);
    std::scoped_lock lock(mutex);
    numbers.clear();
    last_view.ok = false;
}
