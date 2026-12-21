#include "Common.h"

#include <shared_mutex>

#include <DirectXTex.h>

#pragma warning(push)
#pragma warning(disable : 4201) // the decoder's header uses an anonymous struct
#include "../gamedat/AtexReader.h"
#pragma warning(pop)
#include "../gamedat/xentax.h"
#include "GameDat.h"
#include "Textures.h"
#include "Worker.h"

// The archive layout and the way entries are read follow GuildWarsMapBrowser's GWUnpacker (see gamedat/README.md).

namespace {
    constexpr uint8_t kMagic[4] = {0x33, 0x41, 0x4e, 0x1a}; // "3ANa"
    constexpr size_t kMaxView = 0x800000;                   // map the file in windows of at most 8 MB

#pragma pack(push, 1)
    struct MainHeader {
        uint8_t id[4];
        int32_t header_size;
        int32_t sector_size;
        int32_t crc1;
        int64_t mft_offset;
        int32_t mft_size;
        int32_t flags;
    };
    struct MftHeader {
        uint8_t id[4];
        int32_t unk1, unk2, entry_count, unk4, unk5;
    };
    struct MftExpansion {
        int32_t file_number;
        int32_t file_offset;
    };
    struct MftEntry {
        int64_t offset;
        int32_t size; // size on disk
        uint16_t a;   // non-zero: the payload is compressed
        uint8_t b;    // zero marks an empty slot
        uint8_t c;    // this entry's stream number within its file
        int32_t id;   // slot of the next stream of the same file (0 = end)
        int32_t crc;
    };
#pragma pack(pop)
    static_assert(sizeof(MftEntry) == 24);

    std::shared_mutex index_mutex; // the index is read by many threads, and read again when the game has downloaded more of the archive
    std::mutex load_mutex;
    std::atomic<bool> loaded{false};
    HANDLE mapping = nullptr;
    std::vector<MftEntry> slots;
    std::unordered_map<uint32_t, int> file_to_slot;

    DWORD Granularity()
    {
        SYSTEM_INFO info;
        GetSystemInfo(&info);
        return info.dwAllocationGranularity;
    }

    // Read through mapped views: the game's own handle is bound to its I/O port, so ReadFile on it is not safe.
    bool ReadAt(const HANDLE map, const int64_t offset_in, void* buffer, size_t count)
    {
        if (!map) {
            return false;
        }
        static const DWORD granularity = Granularity();
        auto* destination = static_cast<uint8_t*>(buffer);
        auto offset = offset_in;
        while (count > 0) {
            const int64_t base = offset - (offset % granularity);
            const auto delta = static_cast<size_t>(offset - base);
            const auto chunk = std::min(count, kMaxView);
            void* view = MapViewOfFile(map, FILE_MAP_READ, static_cast<DWORD>((static_cast<uint64_t>(base) >> 32) & 0xFFFFFFFF), static_cast<DWORD>(base & 0xFFFFFFFF), delta + chunk);
            if (!view) {
                return false;
            }
            memcpy(destination, static_cast<uint8_t*>(view) + delta, chunk);
            UnmapViewOfFile(view);
            destination += chunk;
            offset += static_cast<int64_t>(chunk);
            count -= chunk;
        }
        return true;
    }

    std::wstring HandlePath(const HANDLE file)
    {
        const DWORD needed = GetFinalPathNameByHandleW(file, nullptr, 0, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (!needed) {
            return {};
        }
        std::wstring path(needed, L'\0');
        const DWORD length = GetFinalPathNameByHandleW(file, path.data(), needed, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (!length || length >= needed) {
            return {};
        }
        path.resize(length);
        return path;
    }

    HANDLE MapIfArchive(const HANDLE file)
    {
        const HANDLE map = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
        if (!map) {
            return nullptr;
        }
        void* head = MapViewOfFile(map, FILE_MAP_READ, 0, 0, sizeof(kMagic));
        const bool is_archive = head && memcmp(head, kMagic, sizeof(kMagic)) == 0;
        if (head) {
            UnmapViewOfFile(head);
        }
        if (is_archive) {
            return map;
        }
        CloseHandle(map);
        return nullptr;
    }

    // The process's own open handles, to find the one that is Gw.dat
    constexpr ULONG kSystemExtendedHandleInformation = 64;
    constexpr ULONG kStatusInfoLengthMismatch = 0xC0000004UL;

    struct SystemHandleEntryEx {
        void* Object;
        ULONG_PTR UniqueProcessId;
        ULONG_PTR HandleValue;
        ULONG GrantedAccess;
        USHORT CreatorBackTraceIndex;
        USHORT ObjectTypeIndex;
        ULONG HandleAttributes;
        ULONG Reserved;
    };
    struct SystemHandleInfoEx {
        ULONG_PTR NumberOfHandles;
        ULONG_PTR Reserved;
        SystemHandleEntryEx Handles[1];
    };
    using NtQuerySystemInformation_t = LONG(__stdcall*)(ULONG, void*, ULONG, ULONG*);

    std::vector<uint8_t> QueryProcessHandles()
    {
        const auto ntdll = GetModuleHandleW(L"ntdll.dll");
        const auto query = ntdll ? reinterpret_cast<NtQuerySystemInformation_t>(GetProcAddress(ntdll, "NtQuerySystemInformation")) : nullptr;
        if (!query) {
            return {};
        }
        std::vector<uint8_t> buffer(0x10000);
        for (;;) {
            ULONG needed = 0;
            const LONG status = query(kSystemExtendedHandleInformation, buffer.data(), static_cast<ULONG>(buffer.size()), &needed);
            if (static_cast<ULONG>(status) == kStatusInfoLengthMismatch) {
                buffer.resize(needed ? needed + 0x10000 : buffer.size() * 2);
                continue;
            }
            if (status != 0) {
                return {};
            }
            return buffer;
        }
    }

    bool AcquireMapping(HANDLE& out_mapping, long long& out_size)
    {
        const auto snapshot = QueryProcessHandles();
        if (snapshot.empty()) {
            return false;
        }
        const auto* info = reinterpret_cast<const SystemHandleInfoEx*>(snapshot.data());
        const ULONG_PTR pid = GetCurrentProcessId();
        for (ULONG_PTR i = 0; i < info->NumberOfHandles; ++i) {
            const auto& entry = info->Handles[i];
            if (entry.UniqueProcessId != pid) {
                continue;
            }
            const auto handle = reinterpret_cast<HANDLE>(entry.HandleValue);
            if (GetFileType(handle) != FILE_TYPE_DISK) {
                continue;
            }
            const auto path = HandlePath(handle);
            if (path.empty() || !(path.ends_with(L".dat") || path.ends_with(L".snapshot"))) {
                continue;
            }
            LARGE_INTEGER size;
            if (!GetFileSizeEx(handle, &size) || size.QuadPart < 1024 * 1024 * 100) {
                continue; // Gw.dat is far bigger than any other .dat in the process
            }
            const auto map = MapIfArchive(handle);
            if (!map) {
                continue;
            }
            out_size = size.QuadPart;
            out_mapping = map;
            return true;
        }
        return false;
    }

    bool ParseIndex()
    {
        HANDLE map = nullptr;
        long long file_size = 0;
        if (!AcquireMapping(map, file_size)) {
            return false;
        }
        MainHeader head = {};
        MftHeader mft_head = {};
        if (!ReadAt(map, 0, &head, sizeof(head)) || memcmp(head.id, kMagic, sizeof(kMagic)) != 0 || !ReadAt(map, head.mft_offset, &mft_head, sizeof(mft_head)) || mft_head.entry_count <= 16 || file_size <= head.mft_offset) {
            CloseHandle(map);
            return false;
        }
        const int64_t table_bytes = static_cast<int64_t>(mft_head.entry_count) * 24;
        const int64_t available = file_size - head.mft_offset;
        const auto read_bytes = static_cast<size_t>(std::min(table_bytes, available));
        if (read_bytes < static_cast<size_t>(17 * 24)) {
            CloseHandle(map);
            return false;
        }
        std::vector<uint8_t> table(read_bytes);
        if (!ReadAt(map, head.mft_offset, table.data(), read_bytes)) {
            CloseHandle(map);
            return false;
        }
        const auto slot_count = static_cast<int>(read_bytes / 24);
        std::vector<MftEntry> new_slots(static_cast<size_t>(slot_count));
        memcpy(new_slots.data(), table.data(), static_cast<size_t>(slot_count) * 24);

        // The file id list is the second MFT entry (slot 2; slot 0 is the header and 1..15 are reserved)
        const auto& hash_list = new_slots[2];
        std::vector<MftExpansion> expansions(static_cast<size_t>(hash_list.size / static_cast<int>(sizeof(MftExpansion))));
        if (!expansions.empty() && !ReadAt(map, hash_list.offset, expansions.data(), expansions.size() * sizeof(MftExpansion))) {
            CloseHandle(map);
            return false;
        }
        std::unordered_map<uint32_t, int> new_index;
        new_index.reserve(expansions.size());
        for (const auto& expansion : expansions) {
            if (expansion.file_offset >= 16 && expansion.file_offset < slot_count) {
                new_index[static_cast<uint32_t>(expansion.file_number)] = expansion.file_offset;
            }
        }
        if (new_index.empty()) {
            CloseHandle(map);
            return false;
        }
        const auto old_mapping = mapping;
        mapping = map;
        slots = std::move(new_slots);
        file_to_slot = std::move(new_index);
        if (old_mapping) {
            CloseHandle(old_mapping);
        }
        return true;
    }

    // The game downloads maps and other files as they are first needed and adds them to the archive, so a file that was not
    // there when the index was read may be there now. Read again, though not more than once in a while.
    bool RefreshIndex()
    {
        static std::atomic<ULONGLONG> next_allowed{0};
        const auto now = GetTickCount64();
        auto allowed = next_allowed.load();
        if (now < allowed || !next_allowed.compare_exchange_strong(allowed, now + 8000)) {
            return false;
        }
        std::unique_lock lock(index_mutex);
        const auto before = file_to_slot.size();
        const bool done = ParseIndex();
        Log::Log("Gw.dat: the index was read again: %zu entries, it had %zu", file_to_slot.size(), before);
        return done;
    }

    bool EnsureLoaded()
    {
        if (loaded.load(std::memory_order_acquire)) {
            return true;
        }
        std::scoped_lock lock(load_mutex);
        if (!loaded.load(std::memory_order_relaxed) && ParseIndex()) {
            loaded.store(true, std::memory_order_release);
            Log::Log("Gw.dat found: %zu entries", file_to_slot.size());
        }
        return loaded.load(std::memory_order_relaxed);
    }

    bool ReadRaw(const uint32_t file_id, const uint32_t stream_id, std::vector<uint8_t>& input, bool& compressed)
    {
        const auto found = file_to_slot.find(file_id);
        if (found == file_to_slot.end()) {
            return false;
        }
        // A file's streams form a linked list: c is the stream number, id the next stream's slot
        int index = found->second;
        const MftEntry* entry = nullptr;
        for (int guard = 0; guard < 256; ++guard) {
            if (index < 16 || index >= static_cast<int>(slots.size())) {
                return false;
            }
            const auto& candidate = slots[static_cast<size_t>(index)];
            if (candidate.c == stream_id) {
                entry = &candidate;
                break;
            }
            index = candidate.id;
            if (index <= 0) {
                return false;
            }
        }
        if (!entry || !entry->b || entry->size <= 0) {
            return false;
        }
        input.resize(static_cast<size_t>(entry->size));
        compressed = entry->a != 0;
        return ReadAt(mapping, entry->offset, input.data(), static_cast<size_t>(entry->size));
    }

    // ---- texture decoding ----

    bool DecodeDds(const uint8_t* bytes, const size_t size, std::vector<uint32_t>& argb, int& width, int& height)
    {
        DirectX::ScratchImage image;
        if (FAILED(DirectX::LoadFromDDSMemory(bytes, size, DirectX::DDS_FLAGS_NONE, nullptr, image))) {
            return false;
        }
        DirectX::ScratchImage converted;
        const auto& meta = image.GetMetadata();
        const auto result = DirectX::IsCompressed(meta.format) ? DirectX::Decompress(image.GetImages(), image.GetImageCount(), meta, DXGI_FORMAT_B8G8R8A8_UNORM, converted)
                                                               : DirectX::Convert(image.GetImages(), image.GetImageCount(), meta, DXGI_FORMAT_B8G8R8A8_UNORM, DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, converted);
        if (FAILED(result)) {
            return false;
        }
        const auto* first = converted.GetImage(0, 0, 0);
        if (!first || !first->width || !first->height) {
            return false;
        }
        width = static_cast<int>(first->width);
        height = static_cast<int>(first->height);
        argb.resize(first->width * first->height);
        for (size_t y = 0; y < first->height; ++y) {
            memcpy(&argb[y * first->width], first->pixels + y * first->rowPitch, first->width * 4);
        }
        return true;
    }

    bool DecodeTexture(const uint32_t file_id, const uint32_t stream_id, std::vector<uint32_t>& argb, int& width, int& height)
    {
        std::vector<uint8_t> bytes;
        if (!GameDat::ReadFile(file_id, bytes, stream_id) || bytes.size() < 4) {
            return false;
        }
        // A model file ("ffna") can carry its picture as a chunk of its own (type 0xFA3): a few weapons keep their icon this way
        if (memcmp(bytes.data(), "ffna", 4) == 0) {
            constexpr uint32_t kInlineTexture = 0xFA3;
            size_t at = 5;
            bool found = false;
            while (at + 8 <= bytes.size()) {
                uint32_t id = 0, size = 0;
                memcpy(&id, &bytes[at], 4);
                memcpy(&size, &bytes[at + 4], 4);
                if (at + 8 + static_cast<size_t>(size) > bytes.size()) {
                    break;
                }
                if (id == kInlineTexture) {
                    bytes.erase(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(at + 8));
                    bytes.resize(size);
                    found = true;
                    break;
                }
                at += 8 + static_cast<size_t>(size);
            }
            if (!found || bytes.size() < 4) {
                return false;
            }
        }
        if (memcmp(bytes.data(), "DDS", 3) == 0) {
            return DecodeDds(bytes.data(), bytes.size(), argb, width, height);
        }
        if (memcmp(bytes.data(), "ATEX", 4) != 0 && memcmp(bytes.data(), "ATTX", 4) != 0) {
            return false;
        }
        const auto texture = ProcessImageFile(bytes.data(), static_cast<int>(bytes.size()));
        if (texture.width <= 0 || texture.height <= 0 || texture.rgba_data.empty()) {
            return false;
        }
        width = texture.width;
        height = texture.height;
        argb.resize(static_cast<size_t>(texture.width) * texture.height);
        // the decoder's "RGBA" is really B8G8R8A8 in memory, which is what an A8R8G8B8 texture wants
        for (size_t i = 0; i < argb.size() && i < texture.rgba_data.size(); ++i) {
            argb[i] = texture.rgba_data[i].dw;
        }
        return true;
    }

    // The red of a dye bottle's liquid turned to another colour; what is not red (the glass, the cap) is left. The numbers are the hue
    // in degrees, then how much saturation and brightness are kept.
    struct DyeLook {
        float hue;
        float saturation;
        float brightness;
    };

    bool DyeLookFor(const uint32_t dye, DyeLook& look)
    {
        switch (dye) {
            case 2: look = {215.f, 1.f, 1.f}; return true;     // blue
            case 3: look = {120.f, 1.f, 0.95f}; return true;   // green
            case 4: look = {285.f, 1.f, 1.f}; return true;     // purple
            case 6: look = {52.f, 1.f, 1.2f}; return true;     // yellow
            case 7: look = {24.f, 0.8f, 0.58f}; return true;   // brown
            case 8: look = {26.f, 1.f, 1.05f}; return true;    // orange
            case 9: look = {210.f, 0.12f, 1.0f}; return true;  // silver
            case 10: look = {0.f, 0.15f, 0.3f}; return true;   // black
            case 11: look = {0.f, 0.08f, 0.62f}; return true;  // gray
            case 12: look = {0.f, 0.04f, 1.25f}; return true;  // white
            case 13: look = {335.f, 0.6f, 1.12f}; return true; // pink
            default: return false;                             // red, or none: as it is
        }
    }

    void Recolor(std::vector<uint32_t>& pixels, const DyeLook& look)
    {
        for (auto& pixel : pixels) {
            const auto alpha = pixel >> 24;
            if (alpha == 0) {
                continue;
            }
            const float r = static_cast<float>((pixel >> 16) & 0xFF) / 255.f;
            const float g = static_cast<float>((pixel >> 8) & 0xFF) / 255.f;
            const float b = static_cast<float>(pixel & 0xFF) / 255.f;
            const float high = std::max({r, g, b});
            const float low = std::min({r, g, b});
            const float delta = high - low;
            if (high < 0.12f || delta < 0.2f || high <= 0.f) {
                continue;
            }
            const float saturation = delta / high;
            float hue = 0.f;
            if (high == r) {
                hue = 60.f * std::fmod((g - b) / delta, 6.f);
            }
            else if (high == g) {
                hue = 60.f * ((b - r) / delta + 2.f);
            }
            else {
                hue = 60.f * ((r - g) / delta + 4.f);
            }
            if (hue < 0.f) {
                hue += 360.f;
            }
            if (!((hue < 22.f || hue > 338.f) && saturation > 0.35f)) {
                continue; // not the liquid
            }
            const float new_saturation = std::clamp(saturation * look.saturation, 0.f, 1.f);
            const float new_value = std::clamp(high * look.brightness, 0.f, 1.f);
            const float c = new_value * new_saturation;
            const float x = c * (1.f - std::fabs(std::fmod(look.hue / 60.f, 2.f) - 1.f));
            const float m = new_value - c;
            float nr = 0.f, ng = 0.f, nb = 0.f;
            const int sector = static_cast<int>(look.hue / 60.f) % 6;
            switch (sector) {
                case 0: nr = c; ng = x; break;
                case 1: nr = x; ng = c; break;
                case 2: ng = c; nb = x; break;
                case 3: ng = x; nb = c; break;
                case 4: nr = x; nb = c; break;
                default: nr = c; nb = x; break;
            }
            const auto to_byte = [](const float value) { return static_cast<uint32_t>(std::clamp(value * 255.f + 0.5f, 0.f, 255.f)); };
            pixel = (alpha << 24) | (to_byte(nr + m) << 16) | (to_byte(ng + m) << 8) | to_byte(nb + m);
        }
    }

    struct Wanted {
        IDirect3DTexture9** slot;
        uint32_t file_id;
        uint32_t stream_id;
        GameDat::Finish finish;
    };

    void Silver(std::vector<uint32_t>& pixels)
    {
        for (auto& pixel : pixels) {
            const auto r = (pixel >> 16) & 255u, g = (pixel >> 8) & 255u, b = pixel & 255u;
            const auto light = (54 * r + 183 * g + 19 * b + 128) >> 8;
            // Cool the midtones without tinting black shadows or white reflections.
            const auto cool = std::min(light, 255u - light) / 12;
            pixel = (pixel & 0xff000000u) | ((light - cool) << 16) | (light << 8) | (light + cool);
        }
    }

    std::mutex textures_mutex;
    std::map<uint64_t, IDirect3DTexture9**> textures;
    std::vector<Wanted> deferred;
    std::atomic<bool> retry_running{false};

    void Decode(const Wanted wanted)
    {
        std::vector<uint32_t> argb;
        int width = 0, height = 0;
        if (DecodeTexture(wanted.file_id, wanted.stream_id, argb, width, height)) {
            if (wanted.finish == GameDat::Finish::Silver)
                Silver(argb);
            Textures::QueueArgb(wanted.slot, std::move(argb), width, height);
        }
        else if (!loaded.load(std::memory_order_acquire)) {
            // The game had not opened the archive yet; try again once it has
            std::scoped_lock lock(textures_mutex);
            deferred.push_back(wanted);
        }
    }
} // namespace

bool GameDat::IsLoaded()
{
    return loaded.load(std::memory_order_acquire);
}

bool GameDat::ReadFile(const uint32_t file_id, std::vector<uint8_t>& out, const uint32_t stream_id)
{
    out.clear();
    if (!file_id || !EnsureLoaded()) {
        return false;
    }
    std::vector<uint8_t> input;
    bool compressed = false;
    bool read = false;
    bool missing = false;
    {
        std::shared_lock lock(index_mutex);
        read = ReadRaw(file_id, stream_id, input, compressed);
        missing = !read && !file_to_slot.contains(file_id);
    }
    if (!read && missing && RefreshIndex()) {
        std::shared_lock lock(index_mutex);
        read = ReadRaw(file_id, stream_id, input, compressed);
    }
    if (!read) {
        return false;
    }
    if (compressed) {
        unsigned char* output = nullptr;
        int output_size = 0;
        UnpackGWDat(input.data(), static_cast<int>(input.size()), output, output_size);
        if (output) {
            if (output_size > 0) {
                out.assign(output, output + output_size);
            }
            delete[] output;
        }
    }
    else {
        out = std::move(input);
    }
    return !out.empty();
}

bool GameDat::ReadImage(const uint32_t file_id, std::vector<uint32_t>& argb, int& width, int& height)
{
    return DecodeTexture(file_id, 0, argb, width, height);
}

IDirect3DTexture9** GameDat::Texture(const uint32_t file_id, const uint32_t stream_id, const Finish finish)
{
    if (!file_id) {
        return nullptr;
    }
    // Reserve the high bit for finishes, separate from the dye IDs in bits 48-55.
    const auto key = (static_cast<uint64_t>(finish) << 63) | (static_cast<uint64_t>(stream_id) << 32) | file_id;
    {
        std::scoped_lock lock(textures_mutex);
        if (const auto found = textures.find(key); found != textures.end()) {
            return found->second;
        }
    }
    const auto slot = Textures::NewSlot();
    {
        std::scoped_lock lock(textures_mutex);
        textures[key] = slot;
    }
    const Wanted wanted{slot, file_id, stream_id, finish};
    Worker::Enqueue([wanted] { Decode(wanted); });
    return slot;
}

void GameDat::Describe(const uint32_t file_id, const char* what)
{
    static std::set<uint32_t> told;
    static std::mutex told_mutex;
    {
        std::scoped_lock lock(told_mutex);
        if (!told.insert(file_id).second) {
            return;
        }
    }
    std::string name = what;
    Worker::Enqueue([file_id, name] {
        for (uint32_t stream = 0; stream < 4; stream++) {
            std::vector<uint8_t> bytes;
            if (!ReadFile(file_id, bytes, stream)) {
                Log::Log("archive file %u (%s) stream %u: not readable", file_id, name.c_str(), stream);
                continue;
            }
            char head[40] = {};
            for (size_t i = 0; i < std::min<size_t>(bytes.size(), 12); i++) {
                snprintf(head + i * 3, 4, "%02X ", bytes[i]);
            }
            std::vector<uint32_t> argb;
            int width = 0, height = 0;
            const bool picture = DecodeTexture(file_id, stream, argb, width, height);
            Log::Log("archive file %u (%s) stream %u: %zu bytes, starts %s, %s %dx%d", file_id, name.c_str(), stream, bytes.size(), head, picture ? "a picture" : "not a picture", width, height);
        }
    });
}

IDirect3DTexture9** GameDat::DyedTexture(const uint32_t file_id, const uint32_t stream_id, const uint32_t dye)
{
    DyeLook look{};
    if (!file_id || !DyeLookFor(dye, look)) {
        return Texture(file_id, stream_id);
    }
    const auto key = (static_cast<uint64_t>(dye) << 48) | (static_cast<uint64_t>(stream_id) << 32) | file_id;
    {
        std::scoped_lock lock(textures_mutex);
        if (const auto found = textures.find(key); found != textures.end()) {
            return found->second;
        }
    }
    const auto slot = Textures::NewSlot();
    {
        std::scoped_lock lock(textures_mutex);
        textures[key] = slot;
    }
    Worker::Enqueue([slot, file_id, stream_id, look, key] {
        std::vector<uint32_t> argb;
        int width = 0, height = 0;
        if (DecodeTexture(file_id, stream_id, argb, width, height)) {
            Recolor(argb, look);
            Textures::QueueArgb(slot, std::move(argb), width, height);
        }
        else {
            // not there yet (the archive may not be open): ask again the next time
            std::scoped_lock lock(textures_mutex);
            textures.erase(key);
        }
    });
    return slot;
}

void GameDat::Update()
{
    static ULONGLONG next_retry = 0;
    {
        std::scoped_lock lock(textures_mutex);
        if (deferred.empty()) {
            return;
        }
    }
    const auto now = GetTickCount64();
    if (now < next_retry || retry_running.exchange(true)) {
        return;
    }
    next_retry = now + 2000;
    Worker::Enqueue([] {
        if (EnsureLoaded()) {
            std::vector<Wanted> retry;
            {
                std::scoped_lock lock(textures_mutex);
                retry.swap(deferred);
            }
            for (const auto& wanted : retry) {
                Decode(wanted);
            }
        }
        retry_running = false;
    });
}

void GameDat::Shutdown()
{
    std::scoped_lock lock(textures_mutex);
    deferred.clear();
    textures.clear();
}
