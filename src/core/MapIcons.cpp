#include "Common.h"
#include <GWCA/GameEntities/Map.h>

#include "MapIcons.h"
#include "Textures.h"

namespace {
    constexpr const char* names[] = {
        "exit", "dungeon", "stairs", "chest", "chest_opened", "shrine", "weapon_crafter", "weapons", "armor", "fashion", "rare_material", "material", "scroll",
        "rune", "dye", "merchant", "trader", "skill_trainer", "guild", "priest", "npc", "quest", "marker", "flag", "door", "stairs_up", "stairs_down", "key", "lock", "boss", "dead_hero", "boss", "skull", "skull", "bank", "note", "dungeon_chest", "tameable", "friendly_npc", "custom_marker"};
    static_assert(std::size(names) == static_cast<size_t>(MapIcons::Icon::Count));

    IDirect3DTexture9** textures[std::size(names)] = {};
} // namespace

MapIcons::Icon MapIcons::BossFor(const GW::AreaInfo* area)
{
    return area && area->type == GW::RegionType::ExplorableZone ? Icon::Champion : Icon::Boss;
}

bool MapIcons::IsDungeonChest(const std::string& name)
{
    // the chests that appear when a dungeon's last boss is beaten, by the names the Guild Wars Wiki gives them
    static const std::set<std::string> chests = {
        "chest of kathandrax", "hidesplitter's chest", "murakai's chest", "prismatic chest", "havok's chest", "chest of burrows", "frostmaw's chest",
        "dragrimmar chest", "destroyer chest", "zoldark's chest", "eldritch chest", "fendi's chest", "oola's chest", "arachni's spoils",
        "chest of the slaver", "hierophant's chest", "mountain heart chest", "bogroot chest", "bogroot's chest", "chest of wintersday"};
    std::string lower = name;
    std::ranges::transform(lower, lower.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return chests.contains(lower);
}

bool MapIcons::Draw(ImDrawList* draw_list, const Icon icon, const ImVec2& centre, const float size, const ImU32 tint)
{
    const auto index = static_cast<size_t>(icon);
    if (index >= std::size(names)) {
        return false;
    }
    if (!textures[index]) {
        const auto path = icon == Icon::Key ? std::string("ui/map_key.png") : icon == Icon::Lock ? std::string("ui/map_lock.png") : std::format("gw2/map/{}.png", names[index]);
        const auto variant = icon == Icon::Champion ? Textures::Variant::Champion
                           : icon == Icon::Corpse ? Textures::Variant::Corpse : Textures::Variant::Original;
        textures[index] = Textures::FromAsset(path, variant);
    }
    if (!textures[index] || !*textures[index]) {
        return false;
    }
    // the painted ones have thin shapes with room around them, and read as smaller than the rest
    const bool painted = icon == Icon::WeaponCrafter || icon == Icon::Weapons || icon == Icon::Armor || icon == Icon::Material;
    const auto half = size * (painted ? 0.62f : 0.5f);
    draw_list->AddImage(*textures[index], {centre.x - half, centre.y - half}, {centre.x + half, centre.y + half}, {0.f, 0.f}, {1.f, 1.f}, tint);
    return true;
}
