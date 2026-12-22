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
    bool refresh = false;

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
            if (const auto request = WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH)) {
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

        if (bits.size() < 220)
            return false;
        const auto flags = [&](size_t offset, auto& entries) {
            at = offset;
            for (auto& entry : entries)
                entry = read(1) != 0;
        };
        flags(0, out.armor);
        flags(32, out.companions);
        flags(64, out.titles);
        flags(128, out.weapons);
        at = 192;
        for (auto& rarity : out.minis)
            rarity = read(7);

        out.points = {};
        out.total = 0;
        for (int i = 0; i < HallOfMonuments::Count; ++i) {
            for (const auto& goal : HallOfMonuments::Goals(out, static_cast<HallOfMonuments::Monument>(i))) {
                if (goal.Complete())
                    out.points[i] += goal.points;
            }
            out.total += out.points[i];
        }
        return true;
    }

    void Fetch(const std::string name)
    {
        HallOfMonuments::Stats result;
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
        if (result.ready) {
            SYSTEMTIME now{};
            GetLocalTime(&now);
            result.checked_at = std::format("{:02}:{:02}:{:02}", now.wHour, now.wMinute, now.wSecond);
        }
        result.loading = false;
        {
            std::scoped_lock lock(mutex);
            if (requested_name == name) {
                if (result.failed && stats.ready) {
                    stats.loading = false;
                    stats.failed = true;
                    stats.error = result.error;
                }
                else {
                    result.unchanged = stats.ready && stats.titles == result.titles && stats.companions == result.companions &&
                        stats.weapons == result.weapons && stats.armor == result.armor && stats.minis == result.minis;
                    stats = result;
                }
            }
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
    std::string name;
    if (enabled) {
        if (const auto raw = GW::PlayerMgr::GetPlayerName(); raw && *raw)
            name = Text::Utf8(raw);
    }
    {
        std::scoped_lock lock(mutex);
        if (name != requested_name) {
            requested_name = name;
            stats = {};
            refresh = false;
        }
        if (name.empty() || fetching || (!refresh && (stats.ready || stats.failed))) {
            return;
        }
        fetching = true;
        refresh = false;
        stats.loading = true;
    }
    Worker::Enqueue([name] { Fetch(name); });
}

void HallOfMonuments::Refresh()
{
    std::scoped_lock lock(mutex);
    refresh = true;
}

HallOfMonuments::Stats HallOfMonuments::Get()
{
    std::scoped_lock lock(mutex);
    return stats;
}
