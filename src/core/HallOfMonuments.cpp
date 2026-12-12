#include "Common.h"

#include <winhttp.h>

#include <GWCA/GameContainers/Array.h>
#include <GWCA/Managers/PlayerMgr.h>

#include "HallOfMonuments.h"
#include "Log.h"
#include "Text.h"
#include "Worker.h"

#pragma comment(lib, "winhttp.lib")

namespace {
    std::mutex mutex;
    HallOfMonuments::Stats stats;
    std::string requested_name;
    bool fetching = false;

    std::string UcWords(std::string text)
    {
        bool start = true;
        for (auto& c : text) {
            const auto ch = static_cast<unsigned char>(c);
            if (start && ch >= 'a' && ch <= 'z') {
                c = static_cast<char>(ch - 'a' + 'A');
            }
            else if (!start && ch >= 'A' && ch <= 'Z') {
                c = static_cast<char>(ch - 'A' + 'a');
            }
            start = ch == ' ' || ch == '\'' || ch == '-';
        }
        return text;
    }

    std::string EscapeUrl(const std::string& text)
    {
        static constexpr char hex[] = "0123456789ABCDEF";
        std::string out;
        for (const auto c : text) {
            const auto ch = static_cast<unsigned char>(c);
            if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
                out.push_back(c);
            }
            else {
                out.push_back('%');
                out.push_back(hex[ch >> 4]);
                out.push_back(hex[ch & 15]);
            }
        }
        return out;
    }

    bool Download(const std::wstring& host, const std::wstring& path, std::string& body)
    {
        const auto session = WinHttpOpen(L"GWCompanion HoM", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session) {
            return false;
        }
        bool ok = false;
        if (const auto connection = WinHttpConnect(session, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0)) {
            if (const auto request = WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)) {
                if (WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(request, nullptr)) {
                    DWORD status = 0;
                    DWORD size = sizeof(status);
                    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX);
                    if (status >= 200 && status < 300) {
                        DWORD available = 0;
                        do {
                            available = 0;
                            if (!WinHttpQueryDataAvailable(request, &available) || available == 0) {
                                break;
                            }
                            std::string chunk(available, '\0');
                            DWORD read = 0;
                            if (!WinHttpReadData(request, chunk.data(), available, &read) || read == 0) {
                                break;
                            }
                            body.append(chunk.data(), read);
                        } while (available > 0);
                        ok = true;
                    }
                }
                WinHttpCloseHandle(request);
            }
            WinHttpCloseHandle(connection);
        }
        WinHttpCloseHandle(session);
        return ok;
    }

    int BitValue(const char c)
    {
        if (c >= 'A' && c <= 'Z') {
            return c - 'A';
        }
        if (c >= 'a' && c <= 'z') {
            return 26 + c - 'a';
        }
        if (c >= '0' && c <= '9') {
            return 52 + c - '0';
        }
        if (c == '+') {
            return 62;
        }
        if (c == '/') {
            return 63;
        }
        return -1;
    }

    bool Decode(const std::string& code, HallOfMonuments::Stats& out)
    {
        std::vector<uint8_t> bits;
        bits.reserve(code.size() * 6);
        for (const auto c : code) {
            const auto value = BitValue(c);
            if (value < 0) {
                return false;
            }
            for (int i = 0; i < 6; i++) {
                bits.push_back(static_cast<uint8_t>((value >> i) & 1));
            }
        }
        size_t at = 0;
        const auto read = [&bits, &at](const int count) {
            uint32_t value = 0;
            for (int i = 0; i < count && at < bits.size(); i++) {
                value |= static_cast<uint32_t>(bits[at++]) << i;
            }
            return value;
        };

        // Resilience: 20 armour entries
        uint32_t tally = 0;
        std::array<bool, 20> armour{};
        for (auto& entry : armour) {
            entry = read(1) != 0;
            tally += entry ? 1 : 0;
        }
        auto resilience = 0u;
        resilience += tally >= 1 ? 1 : 0;
        resilience += tally >= 3 ? 1 : 0;
        resilience += tally >= 5 ? 2 : 0;
        resilience += tally >= 7 ? 1 : 0;
        resilience += armour[2] || armour[3] ? 1 : 0;
        resilience += armour[7] ? 1 : 0;
        resilience += armour[13] ? 1 : 0;
        at = 32;

        // Fellowship: 31 companions, animal companions at 24-27
        tally = 0;
        bool hero = false, pet = false, rare_pet = false;
        for (int i = 0; i < 31; i++) {
            if (!read(1)) {
                continue;
            }
            tally++;
            if (i >= 24 && i <= 27) {
                pet = true;
                rare_pet = rare_pet || i >= 25;
            }
            else {
                hero = true;
            }
        }
        auto fellowship = 0u;
        fellowship += hero ? 1 : 0;
        fellowship += pet ? 1 : 0;
        fellowship += rare_pet ? 1 : 0;
        fellowship += tally >= 5 ? 2 : 0;
        fellowship += tally >= 10 ? 1 : 0;
        fellowship += tally >= 20 ? 1 : 0;
        fellowship += tally >= 30 ? 1 : 0;
        at = 64;

        // Honor: 54 title statues
        tally = 0;
        bool pvp = false;
        for (int i = 0; i < 54; i++) {
            if (!read(1)) {
                continue;
            }
            tally++;
            pvp = pvp || i == 0 || i == 1 || i == 3 || i == 4 || i == 52 || i == 53;
        }
        auto honor = 3u; // accounts linked
        honor += tally >= 1 ? 2 : 0;
        honor += tally >= 5 ? 3 : 0;
        honor += tally >= 10 ? 1 : 0;
        honor += tally >= 15 ? 1 : 0;
        honor += tally >= 20 ? 1 : 0;
        honor += tally >= 25 ? 1 : 0;
        honor += tally >= 30 ? 1 : 0;
        honor += tally >= 35 ? 1 : 0;
        honor += tally >= 40 ? 1 : 0;
        honor += pvp ? 3 : 0;
        at = 128;

        // Valor: 32 weapons
        tally = 0;
        bool destroyer = false, tormented = false, oppressor = false;
        for (int i = 0; i < 32; i++) {
            if (!read(1)) {
                continue;
            }
            tally++;
            destroyer = destroyer || i <= 10;
            tormented = tormented || (i >= 11 && i <= 21);
            oppressor = oppressor || i >= 22;
        }
        auto valor = 0u;
        valor += tally >= 1 ? 1 : 0;
        valor += tally >= 5 ? 1 : 0;
        valor += tally >= 11 ? 2 : 0;
        valor += tally >= 15 ? 1 : 0;
        valor += destroyer ? 1 : 0;
        valor += tormented ? 1 : 0;
        valor += oppressor ? 1 : 0;
        at = 192;

        // Devotion: four rarities, seven bits each
        const auto common = read(7);
        const auto uncommon = read(7);
        const auto rare = read(7);
        const auto unique = read(7);
        const auto miniatures = common + uncommon + rare + unique;
        auto devotion = 0u;
        devotion += miniatures >= 1 ? 1 : 0;
        devotion += rare > 0 ? 1 : 0;
        devotion += unique > 0 ? 1 : 0;
        devotion += miniatures >= 20 ? 2 : 0;
        devotion += miniatures >= 30 ? 1 : 0;
        devotion += miniatures >= 40 ? 1 : 0;
        devotion += miniatures >= 50 ? 1 : 0;

        out.points = {honor, devotion, fellowship, valor, resilience};
        out.total = honor + devotion + fellowship + valor + resilience;
        return true;
    }

    void Fetch(const std::string name)
    {
        HallOfMonuments::Stats result;
        result.loading = true;
        {
            std::scoped_lock lock(mutex);
            stats = result;
        }

        std::string body;
        const auto path = std::wstring(L"/character/") + Text::Wide(EscapeUrl(UcWords(name)));
        if (!Download(L"hom.guildwars2.com", path, body)) {
            result.loading = false;
            result.failed = true;
            result.error = "request failed";
        }
        else if (const auto key = body.find("\"legacy_bits\":\""); key != std::string::npos) {
            const auto start = key + 15;
            if (const auto end = body.find('"', start); end != std::string::npos) {
                result = {};
                if (!Decode(body.substr(start, end - start), result)) {
                    result.failed = true;
                    result.error = "could not decode the legacy code";
                }
            }
            else {
                result.failed = true;
                result.error = "legacy code missing";
            }
        }
        else {
            result.failed = true;
            result.error = "character not found";
        }
        result.ready = !result.failed;
        result.loading = false;
        {
            std::scoped_lock lock(mutex);
            stats = result;
            fetching = false;
        }
        if (result.failed) {
            Log::Log("hall of monuments: %s", result.error.c_str());
        }
        else {
            Log::Log("hall of monuments: %u/50", result.total);
        }
    }
} // namespace

void HallOfMonuments::Update(const bool enabled)
{
    if (!enabled) {
        return;
    }
    std::string name;
    if (const auto raw = GW::PlayerMgr::GetPlayerName(); raw && *raw) {
        name = Text::Utf8(raw);
    }
    if (name.empty()) {
        return;
    }
    {
        std::scoped_lock lock(mutex);
        if (fetching || (!requested_name.empty() && requested_name == name && (stats.ready || stats.failed))) {
            return;
        }
        fetching = true;
        requested_name = name;
        stats = {};
        stats.loading = true;
    }
    Worker::Enqueue([name] { Fetch(name); });
}

HallOfMonuments::Stats HallOfMonuments::Get()
{
    std::scoped_lock lock(mutex);
    return stats;
}
