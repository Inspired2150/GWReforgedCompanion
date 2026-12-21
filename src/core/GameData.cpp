#include "Common.h"

#include <fstream>

#include <glaze/glaze.hpp>

#include <GWCA/Constants/AgentIDs.h>
#include <GWCA/GameEntities/Agent.h>
#include <GWCA/GameEntities/NPC.h>
#include <GWCA/GameEntities/Map.h>
#include <GWCA/GameEntities/Skill.h>
#include <GWCA/Managers/AgentMgr.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/PartyMgr.h>
#include <GWCA/Managers/SkillbarMgr.h>

#include "GameData.h"
#include "GameDat.h"
#include "Paths.h"
#include "Textures.h"

struct GameDataHealthRecord {
    uint32_t player_number = 0;
    uint32_t max_hp = 0;
    bool hard_mode = false;
    uint32_t map = 0;   // where it was learned, and at what level: a creature of one model can be far stronger in another place
    uint32_t level = 0; // (0 for what was imported from GWToolbox, which knows only the model)
};

struct GameDataHealthDocument {
    std::vector<GameDataHealthRecord> records;
};

struct GameDataToolboxHealth {
    std::map<std::string, uint32_t> health_nm;
    std::map<std::string, uint32_t> health_hm;
};

namespace {
    std::unordered_map<uint32_t, std::unique_ptr<EncString>> skill_names;
    std::unordered_map<uint32_t, std::unique_ptr<EncString>> map_names;

    std::mutex health_mutex;
    // by where (the map), at what level and which model: a dungeon can use a model again for something much stronger
    uint64_t HealthKey(const uint32_t map, const uint32_t level, const uint32_t model) { return (static_cast<uint64_t>(map) << 40) | (static_cast<uint64_t>(level & 0xFF) << 32) | model; }
    std::unordered_map<uint64_t, uint32_t> max_hp_nm;
    std::unordered_map<uint64_t, uint32_t> max_hp_hm;
    bool health_loaded = false;
    std::atomic<bool> health_changed{false};
    clock_t health_saved_at = 0;

    EncString* Decoded(std::unordered_map<uint32_t, std::unique_ptr<EncString>>& cache, const uint32_t key, const uint32_t encoded_id)
    {
        auto& slot = cache[key];
        if (!slot) {
            slot = std::make_unique<EncString>(encoded_id ? encoded_id : 0x3u);
        }
        return slot.get();
    }

    constexpr std::array<Color, 11> profession_colors = {0xFF666666, 0xFFEEAA33, 0xFF55AA00, 0xFF4444BB, 0xFF00AA55, 0xFF8800AA, 0xFFBB3333, 0xFFAA0088, 0xFF00AAAA, 0xFF996600, 0xFF7777CC};

    void SaveHealth()
    {
        std::scoped_lock lock(health_mutex);
        if (!health_changed) {
            return;
        }
        GameDataHealthDocument document;
        const auto add = [&document](const std::unordered_map<uint64_t, uint32_t>& from, const bool hard) {
            for (const auto& [key, max_hp] : from) {
                document.records.push_back({static_cast<uint32_t>(key & 0xFFFFFFFFu), max_hp, hard, static_cast<uint32_t>(key >> 40), static_cast<uint32_t>((key >> 32) & 0xFF)});
            }
        };
        add(max_hp_nm, false);
        add(max_hp_hm, true);
        std::string buffer;
        if (glz::write<glz::opts{.prettify = true}>(document, buffer)) {
            return;
        }
        std::ofstream file(Paths::Data() / L"health.json", std::ios::binary | std::ios::trunc);
        if (!file) {
            return;
        }
        file.write(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        health_changed = false;
        health_saved_at = clock();
    }

    void ImportToolboxHealth()
    {
        const auto documents = Paths::Data().parent_path();
        const auto toolbox = documents / L"GWToolboxpp";
        std::error_code error;
        if (!std::filesystem::exists(toolbox, error)) {
            return;
        }
        std::filesystem::path source;
        for (std::filesystem::recursive_directory_iterator it(toolbox, std::filesystem::directory_options::skip_permission_denied, error), end; it != end; it.increment(error)) {
            if (error) {
                break;
            }
            if (it->is_regular_file(error) && it->path().filename() == L"healthlog.json") {
                source = it->path();
                break;
            }
        }
        if (source.empty()) {
            return;
        }
        std::ifstream file(source, std::ios::binary);
        if (!file) {
            return;
        }
        const std::string buffer{std::istreambuf_iterator(file), {}};
        GameDataToolboxHealth document;
        if (glz::read<glz::opts{.error_on_unknown_keys = false}>(document, buffer)) {
            Log::Log("health cache: could not read %s", source.string().c_str());
            return;
        }
        std::scoped_lock lock(health_mutex);
        const auto import = [](const std::map<std::string, uint32_t>& from, std::unordered_map<uint64_t, uint32_t>& to) {
            for (const auto& [key, value] : from) {
                try {
                    const auto player_number = static_cast<uint32_t>(std::stoul(key));
                    if (player_number != 0 && value > 0 && value < 100000) {
                        to[HealthKey(0, 0, player_number)] = value;
                    }
                }
                catch (...) {
                }
            }
        };
        import(document.health_nm, max_hp_nm);
        import(document.health_hm, max_hp_hm);
        health_changed = true;
        Log::Log("health cache: imported %zu normal and %zu hard mode entries from toolbox", max_hp_nm.size(), max_hp_hm.size());
    }

    void LoadHealth()
    {
        if (health_loaded) {
            return;
        }
        health_loaded = true;
        std::ifstream file(Paths::Data() / L"health.json", std::ios::binary);
        if (file) {
            const std::string buffer{std::istreambuf_iterator(file), {}};
            GameDataHealthDocument document;
            if (!glz::read<glz::opts{.error_on_unknown_keys = false}>(document, buffer)) {
                std::scoped_lock lock(health_mutex);
                for (const auto& record : document.records) {
                    if (record.player_number != 0 && record.max_hp > 0 && record.max_hp < 100000) {
                        (record.hard_mode ? max_hp_hm : max_hp_nm)[HealthKey(record.map, record.level, record.player_number)] = record.max_hp;
                    }
                }
                Log::Log("health cache: loaded %zu normal and %zu hard mode entries", max_hp_nm.size(), max_hp_hm.size());
                return;
            }
            Log::Log("health cache: could not read health.json");
        }
        ImportToolboxHealth();
    }
} // namespace

void GameData::Init()
{
    LoadHealth();
}

void GameData::Update()
{
    if (health_changed && clock() - health_saved_at > 10 * CLOCKS_PER_SEC) {
        SaveHealth();
    }
}

IDirect3DTexture9** GameData::SkillIcon(const GW::Constants::SkillID skill_id)
{
    static IDirect3DTexture9* empty = nullptr;
    const auto skill = GW::SkillbarMgr::GetSkillConstantData(skill_id);
    if (!skill || !skill->icon_file_id) {
        return &empty;
    }
    return GameDat::Texture(skill->icon_file_id);
}

EncString* GameData::SkillName(const GW::Constants::SkillID skill_id)
{
    const auto skill = GW::SkillbarMgr::GetSkillConstantData(skill_id);
    return Decoded(skill_names, static_cast<uint32_t>(skill_id), skill ? skill->name : 0);
}

EncString* GameData::MapName(const GW::Constants::MapID map_id)
{
    const auto area = GW::Map::GetMapInfo(map_id);
    return Decoded(map_names, static_cast<uint32_t>(map_id), area ? area->name_id : 0);
}

Color GameData::ProfessionColor(const GW::Constants::Profession profession)
{
    const auto index = static_cast<size_t>(profession);
    if (index >= profession_colors.size()) {
        return 0;
    }
    // the table is written as 0xAARRGGBB, ImGui wants 0xAABBGGRR
    const auto argb = profession_colors[index];
    return (argb & 0xFF00FF00u) | ((argb & 0xFFu) << 16) | ((argb >> 16) & 0xFFu);
}

IDirect3DTexture9** GameData::ProfessionIcon(const GW::Constants::Profession profession)
{
    return Textures::FromAsset(std::format("gw1/professions/{:02}.png", static_cast<uint32_t>(profession)));
}

namespace {
    std::mutex worked_out_mutex;
    std::unordered_map<uint32_t, uint32_t> worked_out_hp;
} // namespace

void GameData::SetWorkedOutHp(std::unordered_map<uint32_t, uint32_t> by_agent)
{
    std::scoped_lock lock(worked_out_mutex);
    worked_out_hp = std::move(by_agent);
}

uint32_t GameData::MaxHp(const GW::AgentLiving* agent)
{
    if (!agent) {
        return 0;
    }
    uint32_t known = 0;
    // The game does not know a foe's health until it has been hit: until then it says 1, which is a placeholder and not a health
    if (agent->max_hp > 1 && agent->max_hp < 100000) {
        known = agent->max_hp;
    }
    else if (const auto map_agent = GW::Agents::GetMapAgentByID(agent->agent_id)) {
        if (map_agent->max_health > 1.5f && map_agent->max_health < 100000.f) {
            known = static_cast<uint32_t>(std::lround(map_agent->max_health));
        }
    }
    {
        std::scoped_lock lock(worked_out_mutex);
        if (const auto found = worked_out_hp.find(agent->agent_id); found != worked_out_hp.end()) {
            // In the field the live maximum includes temporary bonuses and penalties.
            // In outposts it can stay stale after a gear change. Keep both out of the NPC cache.
            if (known && GW::Map::GetInstanceType() != GW::Constants::InstanceType::Outpost) {
                return known;
            }
            return found->second;
        }
    }
    std::scoped_lock lock(health_mutex);
    auto& remembered = GW::PartyMgr::GetIsPartyInHardMode() ? max_hp_hm : max_hp_nm;
    const auto map = static_cast<uint32_t>(GW::Map::GetMapID());
    const auto exact = HealthKey(map, agent->level, agent->player_number);
    if (known != 0) {
        if (agent->player_number != 0) {
            auto& slot = remembered[exact];
            if (slot != known) {
                slot = known;
                health_changed = true;
            }
        }
        return known;
    }
    // what was learned for this model here at this level; else for it at this level somewhere else; else for the model alone
    if (const auto found = remembered.find(exact); found != remembered.end()) {
        return found->second;
    }
    const auto level_key = HealthKey(0, agent->level, agent->player_number) & 0x000000FFFFFFFFFFull;
    for (const auto& [key, value] : remembered) {
        if ((key & 0x000000FFFFFFFFFFull) == level_key && (key >> 40) != 0) {
            return value;
        }
    }
    const auto legacy = remembered.find(HealthKey(0, 0, agent->player_number));
    return legacy != remembered.end() ? legacy->second : 0;
}

bool GameData::IsMinionOrSpirit(const GW::AgentLiving* agent)
{
    if (!agent || !agent->IsNPC())
        return false;
    if (agent->allegiance == GW::Constants::Allegiance::Minion)
        return true;
    // Pets share the Spirit_Pet allegiance. Hostile summons can also appear as enemies.
    const auto npc = agent->player_number ? GW::Agents::GetNPCByID(agent->player_number) : nullptr;
    return npc && (npc->IsSpirit() || npc->IsMinion());
}

bool GameData::IsBoss(const GW::AgentLiving* agent)
{
    if (!agent || agent->allegiance != GW::Constants::Allegiance::Enemy || !agent->IsNPC() || !agent->player_number)
        return false;

    // Summons can inherit enemy allegiance. Never promote a foe on health or an elite skill alone.
    if (IsMinionOrSpirit(agent))
        return false;
    if (agent->GetHasBossGlow())
        return true;

    // Boss-like foes without a profession aura. Use individual NPC identities, never a shared skin.
    using namespace GW::Constants::ModelID;
    using namespace GW::Constants::ModelID::EotnDungeons;
    switch (agent->player_number) {
        case UW::Dhuum:
        case Deep::Kanaxai:
        case GW::Constants::ModelID::Urgoz::Urgoz:
        case DoA::Fury:
        case DoA::LordJadoth:
        case DoA::BlackBeastOfArgh:
        case DiscOfChaos:
        case PlagueOfDestruction:
        case ZhimMonns:
        case Khabuus:
        case DuncanTheBlack:
        case JusticiarThommis:
        case RandStormweaver:
        case Selvetarm:
        case Forgewright:
        case HavokSoulwail:
        case RragarManeater3:
        case RragarManeater12:
        case Arachni:
        case Hidesplitter:
        case PrismaticOoze:
        case IlsundurLordofFire:
        case EldritchEttin:
        case TPSRegulartorGolem:
        case MalfunctioningEnduringGolem:
        case CyndrTheMountainHeart:
        case InfernalSiegeWurm:
        case Frostmaw:
        case RemnantOfAntiquities:
        case MurakaiLadyOfTheNight:
        case ZoldarkTheUnholy:
        case FendiNin:
        case SoulOfFendiNin:
            return true;
        default:
            return false;
    }
}

void GameData::FormatValue(char* buffer, const size_t size, const float value)
{
    if (value < 1000.f) {
        snprintf(buffer, size, "%.0f", value);
    }
    else if (value < 10000.f) {
        snprintf(buffer, size, "%.2f k", value / 1000.f);
    }
    else if (value < 1000000.f) {
        snprintf(buffer, size, "%.1f k", value / 1000.f);
    }
    else {
        snprintf(buffer, size, "%.2f m", value / (1000.f * 1000.f));
    }
}

void GameData::Shutdown()
{
    SaveHealth();
    skill_names.clear();
    map_names.clear();
}
