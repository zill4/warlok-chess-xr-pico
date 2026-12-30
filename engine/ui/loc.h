#pragma once

#include <string>
#include <unordered_map>

namespace warlok::ui {

// Ports WarlokLoc gettext .po localization (en / zh-Hans).
class LocStore {
public:
    bool load_po(const std::string& lang_code, const std::string& asset_rel_path);
    void set_language(const std::string& lang_code) { lang_ = lang_code; }
    const std::string& language() const { return lang_; }

    std::string tr(const std::string& english) const;

private:
    std::string lang_ = "en";
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> tables_;
};

} // namespace warlok::ui
