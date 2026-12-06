#pragma once

#include <glaze/glaze.hpp>

#include "Color.h"

// A color is saved as the plain number it is.
template <>
struct glz::meta<Colors::SettingColor> {
    static constexpr auto value = &Colors::SettingColor::value;
};

// Every feature keeps its settings in one struct and registers it by name; they are all saved together in settings.json.
namespace Settings {
    using SaveFunction = std::function<std::string()>;
    using LoadFunction = std::function<void(std::string_view)>;

    void Register(const std::string& name, SaveFunction save, LoadFunction load);

    template <class T>
    void Register(const std::string& name, T* value)
    {
        Register(
            name,
            [value] {
                std::string json;
                if (glz::write_json(*value, json)) {
                    json = "{}";
                }
                return json;
            },
            [value](const std::string_view json) {
                (void)glz::read<glz::opts{.error_on_unknown_keys = false}>(*value, json);
            });
    }

    // Read settings.json and hand each section to whoever registered it.
    void Load();
    // Write every registered section.
    void Save();
} // namespace Settings
