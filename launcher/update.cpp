#include <Windows.h>
#include <bcrypt.h>
#include <winhttp.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <format>
#include <fstream>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include <glaze/glaze.hpp>

#include "update.h"

// What GitHub says of a release, as far as is needed here
namespace GitHubRelease {
    struct Asset {
        std::string name;
        std::string browser_download_url;
        uint64_t size = 0;
        std::optional<std::string> digest; // "sha256:..."
    };
    struct Release {
        std::string tag_name;
        std::vector<Asset> assets;
    };
} // namespace GitHubRelease

namespace {
    constexpr wchar_t kLatest[] = L"https://api.github.com/repos/Inspired2150/GWReforgedCompanion/releases/latest";
    // only what comes from the project's own releases is ever fetched
    constexpr char kOwnDownloads[] = "https://github.com/Inspired2150/GWReforgedCompanion/releases/download/";
    constexpr char kPackage[] = "GWCompanion.zip";
    constexpr wchar_t kLeftovers[] = L"update-leftovers.txt";

    std::mutex mutex;
    Update::Status status;
    GitHubRelease::Asset package;
    std::filesystem::path unpacked; // the folder holding the new files, once Ready
    std::thread worker;
    std::atomic<bool> stopping = false;

    void Set(const Update::Stage stage, const std::string& error = {})
    {
        std::scoped_lock lock(mutex);
        status.stage = stage;
        status.error = error;
    }

    // Fetches a https address, handing what comes in to `take`. False on any failure.
    template <class Take>
    bool Fetch(const std::wstring& address, const DWORD timeout, Take&& take)
    {
        URL_COMPONENTS parts = {sizeof(parts)};
        wchar_t host[256] = {};
        std::wstring path(4096, L'\0');
        parts.lpszHostName = host;
        parts.dwHostNameLength = static_cast<DWORD>(std::size(host));
        parts.lpszUrlPath = path.data();
        parts.dwUrlPathLength = static_cast<DWORD>(path.size());
        parts.dwExtraInfoLength = 1;
        if (!WinHttpCrackUrl(address.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS) {
            return false;
        }
        path.resize(parts.dwUrlPathLength);
        if (parts.lpszExtraInfo) {
            path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
        }

        bool ok = false;
        const auto session = WinHttpOpen(L"GWCompanionLauncher", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (session) {
            WinHttpSetTimeouts(session, timeout, timeout, timeout, timeout);
        }
        const auto connection = session ? WinHttpConnect(session, host, parts.nPort, 0) : nullptr;
        const auto request = connection ? WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
        if (request && WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(request, nullptr)) {
            DWORD code = 0;
            DWORD size = sizeof(code);
            WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX);
            std::array<char, 64 * 1024> buffer{};
            DWORD read = 0;
            ok = code == 200;
            while (ok && !stopping) {
                if (!WinHttpReadData(request, buffer.data(), static_cast<DWORD>(buffer.size()), &read)) {
                    ok = false;
                }
                else if (!read) {
                    break;
                }
                else {
                    ok = take(buffer.data(), static_cast<size_t>(read));
                }
            }
            ok = ok && !stopping;
        }
        if (request) WinHttpCloseHandle(request);
        if (connection) WinHttpCloseHandle(connection);
        if (session) WinHttpCloseHandle(session);
        return ok;
    }

    // "v1.2.3" as numbers; missing parts count as nothing
    std::array<int, 3> Numbers(std::string text)
    {
        std::array<int, 3> numbers{};
        if (!text.empty() && (text[0] == 'v' || text[0] == 'V')) {
            text.erase(0, 1);
        }
        size_t part = 0;
        for (const char c : text) {
            if (c >= '0' && c <= '9') {
                numbers[part] = std::min(numbers[part] * 10 + (c - '0'), 1000000);
            }
            else if (c != '.' || ++part >= numbers.size()) {
                break;
            }
        }
        return numbers;
    }

    void CheckNow()
    {
        std::string body;
        const bool fetched = Fetch(kLatest, 6000, [&body](const char* data, const size_t size) {
            body.append(data, size);
            return body.size() < 1024 * 1024;
        });
        GitHubRelease::Release release;
        if (!fetched || glz::read<glz::opts{.error_on_unknown_keys = false}>(release, body) || Numbers(release.tag_name) <= Numbers(Update::Version())) {
            Set(Update::Stage::Current);
            return;
        }
        const auto found = std::ranges::find_if(release.assets, [](const GitHubRelease::Asset& asset) { return asset.name == kPackage; });
        if (found == release.assets.end() || !found->browser_download_url.starts_with(kOwnDownloads)) {
            Set(Update::Stage::Current);
            return;
        }
        std::scoped_lock lock(mutex);
        package = *found;
        status.version = release.tag_name.starts_with("v") ? release.tag_name.substr(1) : release.tag_name;
        status.stage = Update::Stage::Available;
    }

    std::string Sha256(const std::filesystem::path& file)
    {
        BCRYPT_ALG_HANDLE algorithm = nullptr;
        BCRYPT_HASH_HANDLE hash = nullptr;
        std::string text;
        std::ifstream in(file, std::ios::binary);
        if (in && BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 && BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) == 0) {
            std::array<char, 64 * 1024> buffer{};
            bool ok = true;
            while (ok && (in.read(buffer.data(), buffer.size()), in.gcount() > 0)) {
                ok = BCryptHashData(hash, reinterpret_cast<PUCHAR>(buffer.data()), static_cast<ULONG>(in.gcount()), 0) == 0;
            }
            std::array<unsigned char, 32> digest{};
            if (ok && BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) == 0) {
                for (const auto byte : digest) {
                    text += std::format("{:02x}", byte);
                }
            }
        }
        if (hash) BCryptDestroyHash(hash);
        if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
        return text;
    }

    // Unpacks a zip with the tar that comes with Windows
    bool Unpack(const std::filesystem::path& zip, const std::filesystem::path& into)
    {
        wchar_t system[MAX_PATH] = {};
        GetSystemDirectoryW(system, MAX_PATH);
        const auto tar = std::filesystem::path(system) / L"tar.exe";
        std::wstring command = std::format(L"\"{}\" -xf \"{}\" -C \"{}\"", tar.wstring(), zip.wstring(), into.wstring());
        STARTUPINFOW startup = {sizeof(startup)};
        PROCESS_INFORMATION process = {};
        if (!CreateProcessW(tar.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &process)) {
            return false;
        }
        DWORD code = 1;
        if (WaitForSingleObject(process.hProcess, 120000) == WAIT_OBJECT_0) {
            GetExitCodeProcess(process.hProcess, &code);
        }
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        return code == 0;
    }

    void DownloadNow()
    {
        GitHubRelease::Asset asset;
        {
            std::scoped_lock lock(mutex);
            asset = package;
        }
        std::error_code error;
        const auto work = std::filesystem::temp_directory_path(error) / L"GWCompanionUpdate";
        std::filesystem::remove_all(work, error); // ours alone: what an earlier try left
        const auto into = work / L"files";
        std::filesystem::create_directories(into, error);
        const auto zip = work / L"GWCompanion.zip";
        uint64_t received = 0;
        bool fetched = false;
        {
            std::ofstream out(zip, std::ios::binary | std::ios::trunc);
            fetched = out && Fetch(std::wstring(asset.browser_download_url.begin(), asset.browser_download_url.end()), 30000, [&](const char* data, const size_t size) {
                out.write(data, static_cast<std::streamsize>(size));
                received += size;
                if (asset.size) {
                    std::scoped_lock lock(mutex);
                    status.progress = std::min(1.f, static_cast<float>(received) / static_cast<float>(asset.size));
                }
                return out.good() && received <= asset.size;
            });
        }
        if (!fetched || received != asset.size) {
            Set(Update::Stage::Failed, "The download did not finish.");
            return;
        }
        if (asset.digest && *asset.digest != "sha256:" + Sha256(zip)) {
            Set(Update::Stage::Failed, "The download does not match what was released.");
            return;
        }
        if (!Unpack(zip, into) || !std::filesystem::exists(into / L"GWCompanion" / L"GWCompanion.dll", error)) {
            Set(Update::Stage::Failed, "The download could not be unpacked.");
            return;
        }
        {
            std::scoped_lock lock(mutex);
            unpacked = into / L"GWCompanion";
        }
        Set(Update::Stage::Ready);
    }

    void Run(void (*work)())
    {
        if (worker.joinable()) {
            worker.join();
        }
        worker = std::thread([work] {
            try {
                work();
            }
            catch (...) {
                Set(Update::Stage::Failed, "Something went wrong while updating.");
            }
        });
    }
} // namespace

const char* Update::Version()
{
    return GW_COMPANION_VERSION;
}

void Update::Check()
{
    {
        std::scoped_lock lock(mutex);
        if (status.stage != Stage::Idle && status.stage != Stage::Current) {
            return;
        }
        status.stage = Stage::Checking;
    }
    Run(CheckNow);
}

void Update::Download()
{
    {
        std::scoped_lock lock(mutex);
        if (status.stage != Stage::Available && status.stage != Stage::Failed) {
            return;
        }
        status.stage = Stage::Downloading;
        status.progress = 0.f;
    }
    Run(DownloadNow);
}

Update::Status Update::Get()
{
    std::scoped_lock lock(mutex);
    return status;
}

bool Update::Install(const std::filesystem::path& folder, std::string& error)
{
    std::filesystem::path from;
    {
        std::scoped_lock lock(mutex);
        from = unpacked;
    }
    struct Done {
        std::filesystem::path file;
        std::filesystem::path aside; // where the old one went; empty if there was none
    };
    std::vector<Done> done;
    std::error_code code;
    bool ok = !from.empty();
    for (std::filesystem::recursive_directory_iterator it(from, code), end; ok && !code && it != end; it.increment(code)) {
        if (!it->is_regular_file()) {
            continue;
        }
        const auto target = folder / it->path().lexically_relative(from);
        std::filesystem::create_directories(target.parent_path(), code);
        Done step{target, {}};
        if (std::filesystem::exists(target, code)) {
            // a program or library in use cannot be written over, but it can be renamed
            for (int number = 0; number < 20 && step.aside.empty(); number++) {
                auto aside = target;
                aside += number ? std::format(L".old{}", number) : std::wstring(L".old");
                if (MoveFileExW(target.c_str(), aside.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                    step.aside = aside;
                }
            }
            if (step.aside.empty()) {
                ok = false;
                break;
            }
        }
        done.push_back(step);
        ok = CopyFileW(it->path().c_str(), target.c_str(), FALSE) != 0;
    }
    ok = ok && !code && !done.empty();
    if (!ok) {
        for (auto step = done.rbegin(); step != done.rend(); ++step) {
            DeleteFileW(step->file.c_str());
            if (!step->aside.empty()) {
                MoveFileExW(step->aside.c_str(), step->file.c_str(), MOVEFILE_REPLACE_EXISTING);
            }
        }
        error = "The files here could not be replaced. Download the new version by hand.";
        Set(Stage::Failed, error);
        return false;
    }
    // what was set aside, so that only that is ever removed later
    std::ofstream list(folder / kLeftovers, std::ios::binary | std::ios::app);
    for (const auto& step : done) {
        if (!step.aside.empty()) {
            const auto name = step.aside.lexically_relative(folder).u8string();
            list << std::string(name.begin(), name.end()) << "\n";
        }
    }
    return true;
}

void Update::CleanUp(const std::filesystem::path& folder)
{
    std::vector<std::string> still;
    {
        std::ifstream list(folder / kLeftovers, std::ios::binary);
        if (!list) {
            return;
        }
        for (std::string line; std::getline(list, line);) {
            const std::filesystem::path name(std::u8string(line.begin(), line.end()));
            // only something set aside, inside this folder
            if (name.empty() || name.is_absolute() || std::ranges::find(name, std::filesystem::path(L"..")) != name.end() || !name.extension().wstring().starts_with(L".old")) {
                continue;
            }
            std::error_code code;
            std::filesystem::remove(folder / name, code);
            if (code) {
                still.push_back(line); // still in use: next time
            }
        }
    }
    std::error_code code;
    if (still.empty()) {
        std::filesystem::remove(folder / kLeftovers, code);
        return;
    }
    std::ofstream list(folder / kLeftovers, std::ios::binary | std::ios::trunc);
    for (const auto& line : still) {
        list << line << "\n";
    }
}

void Update::Shutdown()
{
    stopping = true;
    if (worker.joinable()) {
        worker.join();
    }
}
