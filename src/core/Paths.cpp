#include "Common.h"

#include <ShlObj.h>

#include "Paths.h"

namespace {
    std::filesystem::path dll_path, folder_path, data_path, assets_path;
} // namespace

void Paths::Init(const HMODULE module)
{
    wchar_t buffer[MAX_PATH] = {};
    GetModuleFileNameW(module, buffer, MAX_PATH);
    dll_path = buffer;
    folder_path = dll_path.parent_path();
    assets_path = folder_path / L"assets";

    PWSTR documents = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &documents)) && documents) {
        data_path = std::filesystem::path(documents) / L"GWReforgedCompanion";
        CoTaskMemFree(documents);
    }
    else {
        data_path = folder_path / L"data";
    }
    std::error_code ec;
    std::filesystem::create_directories(data_path, ec);
}

const std::filesystem::path& Paths::Dll() { return dll_path; }
const std::filesystem::path& Paths::Folder() { return folder_path; }
const std::filesystem::path& Paths::Data() { return data_path; }
const std::filesystem::path& Paths::Assets() { return assets_path; }
