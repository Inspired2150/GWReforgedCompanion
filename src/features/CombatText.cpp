#include "../core/Common.h"

#include <GWCA/Context/WorldContext.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/PartyMgr.h>
#include <GWCA/Managers/StoCMgr.h>
#include <GWCA/Managers/UIMgr.h>
#include <GWCA/Packets/StoC.h>

#include "../core/EncString.h"
#include "../core/Fonts.h"
#include "../core/Settings.h"
#include "../core/Textures.h"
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
        float row;
        ImVec2 impact;
        bool critical;
        bool block;
        uint32_t target;

        bool Stationary() const { return self || amount > 0; }
        float Lifetime() const { return options.lifetime * 1000.f; }
        float Offset() const { return (self ? (amount > 0 ? 34.f : 6.f) : -12.f) + row * 26.f; }
    };

    GW::HookEntry entry, modifier_entry, attack_entry;
    // The overhead message names the defender. Track our attack targets separately
    // because a pet may be fighting a different enemy, or an arrow may still be in flight.
    struct Attacks {
        ULONGLONG player_until = 0;
        ULONGLONG pet_until = 0;
    };
    std::map<uint32_t, Attacks> attack_targets;
    std::map<std::wstring, EncString> combat_words;
    // Raw single-character tokens observed in overhead messages. Decode them in
    // advance, but still check the actual English word before hiding a message.
    constexpr wchar_t combat_tokens[] = {L'\x02d7', L'\x02d8', L'\x02d9'};

    const std::wstring& CombatWord(const wchar_t* encoded)
    {
        auto [word, added] = combat_words.try_emplace(encoded, encoded);
        if (added) {
            word->second.language(GW::Constants::Language::English);
        }
        return word->second.wstring();
    }

    void OnAttack(GW::HookStatus*, const GW::Packet::StoC::GenericValueTarget* hit)
    {
        namespace Value = GW::Packet::StoC::GenericValueID;
        if (!options.blocks || (hit->Value_id != Value::attack_started && hit->Value_id != Value::attack_skill_activated)) {
            return;
        }
        const auto self = GW::Agents::GetControlledCharacterId();
        if (!self || !hit->caster || !hit->target) {
            return;
        }
        // For attack starts GW names the attacker "target" and the defender "caster".
        if (hit->target != self) {
            const auto pet = GW::PartyMgr::GetPetInfo(self);
            if (!pet || hit->target != pet->agent_id) {
                return;
            }
        }
        const auto now = GetTickCount64();
        std::erase_if(attack_targets, [now](const auto& pair) { return std::max(pair.second.player_until, pair.second.pet_until) < now; });
        auto& attacks = attack_targets[hit->caster];
        (hit->target == self ? attacks.player_until : attacks.pet_until) = now + 3000;
    }

    bool IsBlock(const GW::UI::UIPacket::kAgentOverheadNumber& packet)
    {
        if (!options.blocks || !packet.encoded_str || !*packet.encoded_str) {
            return false;
        }
        // Only replace an explicit block. A miss, dodge or zero damage isn't sufficient.
        const auto token = *packet.encoded_str;
        const wchar_t key[] = {token, 0};
        const auto& text = CombatWord(std::ranges::contains(combat_tokens, token) ? key : packet.encoded_str);
        const bool block = !_wcsicmp(text.c_str(), L"block") || !_wcsicmp(text.c_str(), L"block!") ||
                           !_wcsicmp(text.c_str(), L"blocked") || !_wcsicmp(text.c_str(), L"blocked!");
        const auto found = attack_targets.find(packet.agent_id);
        const auto now = GetTickCount64();
        const bool player = found != attack_targets.end() && found->second.player_until >= now;
        const bool pet = found != attack_targets.end() && found->second.pet_until >= now;
        static unsigned logged = 0;
        if (logged < 40) {
            ++logged;
            Log::Log("Combat text: word %04x (%ls) target %u recent attacks player=%d pet=%d block=%d",
                     static_cast<unsigned>(token), text.c_str(), packet.agent_id, player, pet, block);
        }
        return block && (player || pet);
    }
    using Modifier = GW::Packet::StoC::GenericModifier;
    constexpr ULONGLONG match_ms = 200;
    struct CriticalHit {
        uint32_t target;
        int expected;
        ULONGLONG time;
    };
    std::vector<CriticalHit> pending_crits;
    std::atomic_uint player_crits{}, pet_crits{};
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

    void AddNumber(Number number, ImVec2 at)
    {
        number.impact = at;
        const float spacing = last_view.display.y / 1080.f * options.size;
        constexpr float rows[] = {0, 1, -1, 2, -2, 3, -3};
        for (const float row : rows) {
            number.row = number.self ? row : -row;
            const bool busy = std::ranges::any_of(numbers, [&](const Number& other) {
                if (static_cast<float>(number.start - other.start) > other.Lifetime() * .85f) {
                    return false;
                }
                ImVec2 pos = other.impact;
                const bool shield = number.block || other.block;
                return (other.Stationary() || Anchor(last_view, other, pos)) && std::abs(pos.x - at.x) < (shield ? 85.f : 54.f) * spacing &&
                       std::abs(pos.y - at.y + (other.Offset() - number.Offset()) * spacing) < (shield ? 34.f : 24.f) * spacing;
            });
            if (!busy) {
                break;
            }
        }
        numbers.push_back(number);
    }

    // A modifier only decorates a real floating number. Its fractional damage can
    // round differently or reflect a different max HP, so never draw it as a second hit.
    void OnModifier(GW::HookStatus*, const Modifier* hit)
    {
        if (hit->type != GW::Packet::StoC::GenericValueID::critical || !(hit->value < 0.f)) {
            return;
        }
        const auto self = GW::Agents::GetControlledCharacterId();
        if (!self || !hit->cause_id || hit->target_id == self) {
            return;
        }
        const bool from_pet = hit->cause_id != self;
        if (from_pet) {
            const auto pet = GW::PartyMgr::GetPetInfo(self);
            if (!pet || hit->cause_id != pet->agent_id) {
                return;
            }
        }
        const auto count = ++(from_pet ? pet_crits : player_crits);
        const auto agent = GW::Agents::GetAgentByID(hit->target_id);
        const auto target = agent ? agent->GetAsAgentLiving() : nullptr;
        if (count <= 10) {
            Log::Log("Combat text: %s crit #%u target %u fraction %.5f max hp %u", from_pet ? "pet" : "player", count,
                     hit->target_id, hit->value, target ? target->max_hp : 0u);
        }
        if (!options.critical || !options.outgoing || !target || GW::UI::GetIsWorldMapShowing()) {
            return;
        }
        const auto hp = target->max_hp;
        const int amount = hp > 1 && hp < 100000 && hit->value >= -100.f ? static_cast<int>(std::lround(hit->value * static_cast<float>(hp))) : 0;
        std::scoped_lock lock(mutex);
        const auto now = GetTickCount64();
        std::erase_if(pending_crits, [now](const CriticalHit& hit_info) { return now - hit_info.time > match_ms; });
        for (auto& number : numbers | std::views::reverse) {
            if (number.target == hit->target_id && !number.critical && number.amount < 0 && now - number.start <= match_ms &&
                ((amount && std::abs(number.amount - amount) <= 1) || (!amount && now == number.start))) {
                number.critical = true;
                return;
            }
        }
        pending_crits.push_back({hit->target_id, amount, now});
    }

    bool TakeCritical(uint32_t target, int amount, ULONGLONG now)
    {
        std::erase_if(pending_crits, [now](const CriticalHit& hit) { return now - hit.time > match_ms; });
        auto best = pending_crits.end();
        for (auto it = pending_crits.begin(); it != pending_crits.end(); ++it) {
            if (it->target != target) {
                continue;
            }
            if (it->expected == amount) {
                best = it;
                break;
            }
            if (best == pending_crits.end() && (!it->expected || std::abs(it->expected - amount) <= 1 || now - it->time <= 32)) {
                best = it;
            }
        }
        if (best == pending_crits.end()) {
            return false;
        }
        pending_crits.erase(best);
        return true;
    }

    void OnNumber(GW::HookStatus* status, GW::UI::UIMessage message, void* data, void*)
    {
        if (message == GW::UI::UIMessage::kMapLoaded) {
            attack_targets.clear();
            std::scoped_lock lock(mutex);
            numbers.clear();
            pending_crits.clear();
            last_view.ok = false;
            return;
        }
        if (!data || status->blocked) {
            return;
        }
        const auto& packet = *static_cast<const GW::UI::UIPacket::kAgentOverheadNumber*>(data);
        const bool block = message == GW::UI::UIMessage::kAgentOverheadText;
        if ((!block && packet.h0004 != 0) || !packet.agent_id || GW::UI::GetIsWorldMapShowing()) {
            return;
        }
        const bool self = packet.agent_id == GW::Agents::GetControlledCharacterId();
        if (!(self ? options.incoming : options.outgoing)) {
            return;
        }
        if (block ? (self || !IsBlock(packet)) : (packet.amount > 0 && !options.healing)) {
            return;
        }
        const auto agent = GW::Agents::GetAgentByID(packet.agent_id);
        if (!agent || !agent->GetIsLivingType()) {
            return;
        }
        const float height = agent->height1 > 10.f && agent->height1 < 500.f ? agent->height1 : 100.f;
        std::scoped_lock lock(mutex);
        const auto now = GetTickCount64();
        Number number{block ? 0 : packet.amount, self, agent->x, agent->y, agent->z - (self ? 0.f : height), now, 0.f, {}, false, block, packet.agent_id};
        ImVec2 at;
        if (!last_view.ok || now - last_frame > 250 || !Anchor(last_view, number, at) || numbers.size() >= 96) {
            return;
        }
        if (number.amount < 0 && !self) {
            number.critical = TakeCritical(packet.agent_id, number.amount, now);
        }
        AddNumber(number, at);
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
        const float radius = size * .79f;
        const auto point = [&](ImVec2 p) { return ImVec2{centre.x + p.x * radius, centre.y + p.y * radius}; };
        const auto rim = IM_COL32(114, 9, 3, alpha);
        const auto red = IM_COL32(173, 25, 8, alpha);
        const auto uv = list->_Data->TexUvWhitePixel;
        constexpr int count = static_cast<int>(std::size(tips));
        list->PrimReserve(count * 3, count + 1);
        const auto base = list->_VtxCurrentIdx;
        list->PrimWriteVtx(centre, uv, IM_COL32(205, 35, 10, alpha));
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

    // A continuous gold wash behind a soft, irregular band of ink. Work in the
    // reference's pixel coordinates, with the centre of the text at (0, 0).
    constexpr int block_width = 144, block_height = 64;
    IDirect3DTexture9** block_art = nullptr;

    std::vector<uint32_t> BlockArt()
    {
        std::vector<uint32_t> pixels(block_width * block_height * 4);
        const auto smooth = [](float t) {
            t = std::clamp(t, 0.f, 1.f);
            return t * t * (3.f - 2.f * t);
        };
        for (int j = 0; j < block_height * 2; ++j) {
            for (int i = 0; i < block_width * 2; ++i) {
                const float x = (i + .5f) * .5f - block_width * .5f;
                const float y = (j + .5f) * .5f - block_height * .5f;
                const float dx = std::abs(x + 32.f);
                const float base = 22.f - .48f * dx - .007f * dx * dx;
                const float inside = std::min({20.f - dx, y + 18.f, base - y});
                const float gold = .97f * smooth((inside + 1.4f) / 2.8f);
                const float shade = smooth((y + 17.f) / 39.f);

                // Uneven feathering above and below the word, tapering beyond both ends.
                const float wave = 1.3f * std::sin(x * .24f) + .65f * std::sin(x * .55f + y * .21f);
                const float across = std::max(0.f, std::abs(x - 1.f) - 21.f) / 26.f;
                const float down = (y - 1.f + wave) / (19.f + 2.f * std::sin(.15f * x));
                const float cloud = .74f * smooth(1.08f - across * across - down * down);
                const float paint = gold * (1.f - cloud);
                const float opacity = cloud + paint;
                if (opacity <= 0.f) {
                    continue;
                }
                const auto channel = [&](float bright, float dark, float ink) {
                    return static_cast<uint32_t>((std::lerp(bright, dark, shade) * paint + ink * cloud) / opacity + .5f);
                };
                pixels[j * block_width * 2 + i] = (static_cast<uint32_t>(opacity * 255.f + .5f) << 24) |
                    (channel(252, 173, 31) << 16) | (channel(182, 111, 14) << 8) | channel(59, 39, 13);
            }
        }
        return pixels;
    }

    void DrawBlock(ImDrawList* list, ImVec2 centre, float scale, int alpha)
    {
        const auto font = Fonts::QuestItalic();
        constexpr auto label = "Block!";
        const float size = 22.f * scale;
        const auto extent = font->CalcTextSizeA(size, FLT_MAX, 0.f, label);
        if (block_art && *block_art) {
            const float half_width = block_width * .5f * scale * 1080.f / 1400.f;
            const float half_height = block_height * .5f * scale * 1080.f / 1400.f;
            list->AddImage(*block_art, {centre.x - half_width, centre.y - half_height}, {centre.x + half_width, centre.y + half_height},
                           {0.f, 0.f}, {1.f, 1.f}, IM_COL32(255, 255, 255, alpha));
        }
        const ImVec2 origin{std::round(centre.x - extent.x * .5f), std::round(centre.y - extent.y * .5f)};
        list->AddText(font, size, origin, IM_COL32(230, 105, 84, alpha), label);
    }

    void Paint(ImDrawList* list, const Number& number, ImVec2 at, float t, float scale)
    {
        const bool heal = number.amount > 0;
        const bool hurt = number.self && !heal;
        const auto amount = std::abs(static_cast<int64_t>(number.amount));
        // A brief impact flash, then a steady read and a quick fade. Only the camera
        // moves an outgoing hit relative to the screen.
        const float fade = std::clamp((1.f - t) / .22f, 0.f, 1.f);
        const float pulse = std::max(0.f, 1.f - t * 6.f);
        const float size = (number.critical ? 34.f : amount == 0 ? 16.f : heal ? 22.f : hurt ? 25.f : 28.f) * scale * (1.f + .09f * pulse * pulse);
        const int alpha = static_cast<int>(255.f * fade);
        at.y += number.Offset() * scale;
        if (number.block) {
            DrawBlock(list, at, scale, alpha);
            return;
        }
        const auto text = std::to_string(amount);
        const int flash = static_cast<int>(54.f * pulse);
        const auto ink = heal ? IM_COL32(58 + flash, 222, 44 + flash, alpha)
                         : hurt ? IM_COL32(242, 22 + flash, 14 + flash, alpha) : IM_COL32(255, 255, 251, alpha);
        const auto font = Fonts::Quest();
        const auto extent = font->CalcTextSizeA(size, FLT_MAX, 0.f, text.c_str());
        if (number.critical) {
            CriticalBurst(list, at, size, alpha);
        }
        const ImVec2 top{std::round(at.x - extent.x * .5f), std::round(at.y - extent.y * .5f)};
        const float stroke = std::max(1.f, std::round(scale * .85f));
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
        Toggle("Incoming", &options.incoming, "Damage and healing flash near your feet.");
        Toggle("Healing", &options.healing, "Use green numbers for healing in the enabled directions.");
        Toggle("Critical hits", &options.critical, "Show a red burst behind outgoing critical hits.");
        Note(std::format("Critical hits since load   You {}   Pet {}", player_crits.load(), pet_crits.load()).c_str());
        SliderFloat("Size", &options.size, .65f, 1.8f, "%.2f");
        SliderFloat("Time on screen", &options.lifetime, .25f, 2.5f, "%.2f s");
        Note("Switch a category off to use the game's own numbers. Misses, energy and experience keep their original display.");
        EndCard();
        BeginCard("Blocked attacks", ICON_FA_SHIELD_ALT);
        Toggle("Block indicator", &options.blocks, "Show a shield when an enemy blocks your attack or your pet's. Requires outgoing combat text.");
        const float scale = ImGui::GetIO().DisplaySize.y / 1080.f * options.size;
        const auto pos = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        ImGui::Dummy({width, 58.f * scale});
        DrawBlock(ImGui::GetWindowDrawList(), {pos.x + width * .5f, pos.y + 28.f * scale}, scale, 255);
        EndCard();
    }
}

void CombatText::Init()
{
    Settings::Register(Name(), &options);
    block_art = Textures::NewSlot();
    Textures::QueueArgb(block_art, BlockArt(), block_width * 2, block_height * 2);
    for (const auto token : combat_tokens) {
        const wchar_t key[] = {token, 0};
        CombatWord(key);
    }
    GW::StoC::RegisterPacketCallback<Modifier>(&modifier_entry, OnModifier, -0x8000);
    GW::StoC::RegisterPacketCallback<GW::Packet::StoC::GenericValueTarget>(&attack_entry, OnAttack, -0x8000);
    CompanionWindow::RegisterPage(Name(), Icon(), "Incoming and outgoing damage and healing", DrawPage, 13.5f);
    using Message = GW::UI::UIMessage;
    for (const auto message : {Message::kAgentOverheadNumber, Message::kAgentOverheadFloat, Message::kAgentOverheadText, Message::kMapLoaded}) {
        GW::UI::RegisterUIMessageCallback(&entry, message, OnNumber, -0x8000);
    }
}

void CombatText::Draw(IDirect3DDevice9*)
{
    // Settings load after Init. Update the previous default once, keeping custom timings.
    if (!options.short_flashes) {
        if (options.lifetime == 1.15f) {
            options.lifetime = .44f;
        }
        options.short_flashes = true;
    }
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
        const auto age = now - number.start;
        if (number.Stationary() || Anchor(view, number, at)) {
            Paint(ImGui::GetBackgroundDrawList(), number, at, static_cast<float>(age) / number.Lifetime(), view.display.y / 1080.f * options.size);
        }
    }
}

void CombatText::Shutdown()
{
    GW::UI::RemoveUIMessageCallback(&entry);
    GW::StoC::RemoveCallbacks(&modifier_entry);
    GW::StoC::RemoveCallbacks(&attack_entry);
    attack_targets.clear();
    combat_words.clear();
    std::scoped_lock lock(mutex);
    numbers.clear();
    pending_crits.clear();
    last_view.ok = false;
}
