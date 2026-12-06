#pragma once

#include <filesystem>

// Where things live. Settings and logs go to Documents\GWReforgedCompanion; art that is loaded at runtime sits next to the DLL.
namespace Paths {
    void Init(HMODULE module);

    const std::filesystem::path& Dll();      // GWCompanion.dll
    const std::filesystem::path& Folder();   // the folder the DLL was loaded from
    const std::filesystem::path& Data();     // Documents\GWReforgedCompanion, created on demand
    const std::filesystem::path& Assets();   // <Folder>\assets
} // namespace Paths
