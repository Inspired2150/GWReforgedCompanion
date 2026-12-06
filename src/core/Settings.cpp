#include "Common.h"

#include "Paths.h"
#include "Settings.h"

namespace {
    struct Section {
        std::string name;
        Settings::SaveFunction save;
        Settings::LoadFunction load;
    };

    std::vector<Section>& Sections()
    {
        static std::vector<Section> sections;
        return sections;
    }

    std::filesystem::path SettingsFile()
    {
        return Paths::Data() / L"settings.json";
    }
} // namespace

void Settings::Register(const std::string& name, SaveFunction save, LoadFunction load)
{
    Sections().push_back({name, std::move(save), std::move(load)});
}

void Settings::Load()
{
    std::string text;
    {
        FILE* file = nullptr;
        if (_wfopen_s(&file, SettingsFile().c_str(), L"rb") != 0 || !file) {
            return;
        }
        char buffer[4096];
        size_t read;
        while ((read = fread(buffer, 1, sizeof(buffer), file)) > 0) {
            text.append(buffer, read);
        }
        fclose(file);
    }
    std::map<std::string, glz::raw_json> document;
    if (glz::read<glz::opts{.error_on_unknown_keys = false}>(document, text)) {
        Log::Log("settings.json could not be read, using defaults");
        return;
    }
    for (auto& section : Sections()) {
        if (const auto found = document.find(section.name); found != document.end()) {
            section.load(found->second.str);
        }
    }
}

void Settings::Save()
{
    std::string json = "{";
    bool first = true;
    for (const auto& section : Sections()) {
        if (!first) {
            json += ",";
        }
        first = false;
        json += "\"" + section.name + "\":" + section.save();
    }
    json += "}";
    const auto pretty = glz::prettify_json(json);
    FILE* file = nullptr;
    if (_wfopen_s(&file, SettingsFile().c_str(), L"wb") != 0 || !file) {
        Log::Log("could not write settings.json");
        return;
    }
    fwrite(pretty.data(), 1, pretty.size(), file);
    fclose(file);
}
