#include "Common.h"

#include <fstream>

#include <GWCA/GameEntities/Quest.h>
#include <GWCA/Managers/MapMgr.h>
#include <GWCA/Managers/QuestMgr.h>

#include "Log.h"
#include "Paths.h"
#include "QuestGuard.h"
#include "QuestMarkers.h"

namespace {
    struct Seen {
        uint32_t map = 0;
        float x = 0.f;
        float y = 0.f;
        uint64_t when = 0; // seconds since 1970
    };

    std::mutex mutex;
    std::map<uint32_t, std::vector<Seen>> seen; // by quest; a quest leads to several places as it goes on
    bool loaded = false;
    bool unsaved = false;
    ULONGLONG last_save = 0;

    std::filesystem::path Path()
    {
        return Paths::Data() / L"quest_markers.txt";
    }

    void Load()
    {
        loaded = true;
        std::ifstream file(Path());
        uint32_t quest = 0;
        Seen entry;
        size_t count = 0;
        // Places written before this were saved under the quest's map whatever map you stood on, so their coordinates may belong to
        // another map: those are dropped. From here on the file starts with "v2" and only holds places seen on the map they lead to.
        std::string first;
        if (!(file >> first) || first != "v2") {
            if (!first.empty()) {
                Log::Log("quest markers: dropped the places remembered by an older version (they may have been recorded on another map)");
                unsaved = true;
            }
            return;
        }
        while (file >> quest >> entry.map >> entry.x >> entry.y >> entry.when) {
            seen[quest].push_back(entry);
            count++;
        }
        Log::Log("quest markers: %zu places of %zu quests remembered", count, seen.size());
    }
} // namespace

void QuestMarkers::Save()
{
    std::scoped_lock lock(mutex);
    if (!unsaved) {
        return;
    }
    unsaved = false;
    std::ofstream file(Path(), std::ios::trunc);
    file << "v2\n";
    for (const auto& [quest, list] : seen) {
        for (const auto& entry : list) {
            file << quest << ' ' << entry.map << ' ' << entry.x << ' ' << entry.y << ' ' << entry.when << '\n';
        }
    }
}

void QuestMarkers::Update()
{
    {
        std::scoped_lock lock(mutex);
        if (!loaded) {
            Load();
        }
    }
    if (GW::Map::GetInstanceType() == GW::Constants::InstanceType::Loading) {
        return;
    }
    // the quest you chose, not one the game swaps in for a moment
    const auto quest = QuestGuard::ActiveQuest();
    if (quest && std::isfinite(quest->marker.x) && std::isfinite(quest->marker.y) && quest->map_to == GW::Map::GetMapID() && std::abs(quest->marker.x) < 1.0e6f && std::abs(quest->marker.y) < 1.0e6f) {
        std::scoped_lock lock(mutex);
        auto& list = seen[static_cast<uint32_t>(quest->quest_id)];
        const auto map = static_cast<uint32_t>(quest->map_to);
        const auto known = std::ranges::find_if(list, [&](const Seen& entry) { return entry.map == map && std::hypot(entry.x - quest->marker.x, entry.y - quest->marker.y) < 250.f; });
        const auto now = static_cast<uint64_t>(std::time(nullptr));
        if (known == list.end()) {
            list.push_back({map, quest->marker.x, quest->marker.y, now});
            if (list.size() > 12) {
                list.erase(list.begin());
            }
            unsaved = true;
            Log::Log("quest markers: quest %u leads to map %u at %.0f,%.0f", static_cast<unsigned>(quest->quest_id), map, quest->marker.x, quest->marker.y);
        }
        else if (now - known->when > 3600) {
            known->when = now;
            known->x = quest->marker.x;
            known->y = quest->marker.y;
            unsaved = true;
        }
    }
    if (unsaved && GetTickCount64() - last_save > 30000) {
        last_save = GetTickCount64();
        Save();
    }
}

size_t QuestMarkers::Count()
{
    std::scoped_lock lock(mutex);
    return std::ranges::count_if(seen, [](const auto& entry) { return !entry.second.empty(); });
}

bool QuestMarkers::Known(const GW::Constants::QuestID quest)
{
    std::scoped_lock lock(mutex);
    const auto found = seen.find(static_cast<uint32_t>(quest));
    return found != seen.end() && !found->second.empty();
}

std::vector<QuestMarkers::Place> QuestMarkers::Remembered(const GW::Constants::QuestID quest)
{
    std::scoped_lock lock(mutex);
    std::vector<Place> places;
    if (const auto found = seen.find(static_cast<uint32_t>(quest)); found != seen.end()) {
        for (const auto& entry : found->second) {
            places.push_back({static_cast<GW::Constants::MapID>(entry.map), {entry.x, entry.y}, entry.when});
        }
    }
    std::ranges::sort(places, [](const Place& a, const Place& b) { return a.when > b.when; });
    return places;
}

bool QuestMarkers::Latest(const GW::Constants::QuestID quest, GW::Constants::MapID& map, GW::Vec2f& position)
{
    std::scoped_lock lock(mutex);
    const auto found = seen.find(static_cast<uint32_t>(quest));
    if (found == seen.end() || found->second.empty()) {
        return false;
    }
    const auto& entry = *std::ranges::max_element(found->second, {}, &Seen::when);
    map = static_cast<GW::Constants::MapID>(entry.map);
    position = {entry.x, entry.y};
    return true;
}
