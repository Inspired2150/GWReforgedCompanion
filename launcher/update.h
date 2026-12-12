// Updating GW Companion from its GitHub releases: ask what the newest is, fetch and check it, and put its files in place
// of these.

#pragma once

#include <filesystem>
#include <string>

namespace Update {
    enum class Stage {
        Idle,
        Checking,    // asking GitHub
        Current,     // nothing newer, or GitHub could not be reached
        Available,   // a newer release is out
        Downloading, // fetching and unpacking it
        Ready,       // unpacked and checked: Install() will put it in place
        Failed,      // fetching it went wrong; error says how
    };

    struct Status {
        Stage stage = Stage::Idle;
        std::string version; // of the newer release
        std::string error;
        float progress = 0.f; // of the download, 0 to 1
    };

    // The version this launcher is
    const char* Version();

    // Where a release can be had by hand
    inline constexpr wchar_t kDownloadPage[] = L"https://github.com/Inspired2150/GWReforgedCompanion/releases/latest";

    // Both work in the background; Get() tells how they are doing
    void Check();
    void Download();
    Status Get();

    // Once Ready: puts the new files into `folder`, keeping the old ones aside. All of them or none.
    bool Install(const std::filesystem::path& folder, std::string& error);

    // Removes what an earlier update kept aside, once nothing holds it any longer
    void CleanUp(const std::filesystem::path& folder);

    void Shutdown();
} // namespace Update
