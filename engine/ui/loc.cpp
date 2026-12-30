#include "ui/loc.h"
#include "render/asset_io.h"

#include <sstream>

namespace warlok::ui {

namespace {

std::string unescape_po(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            char c = s[++i];
            if (c == 'n') out.push_back('\n');
            else if (c == 't') out.push_back('\t');
            else if (c == '"') out.push_back('"');
            else if (c == '\\') out.push_back('\\');
            else out.push_back(c);
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

bool extract_quoted(const std::string& line, std::string& out) {
    size_t a = line.find('"');
    size_t b = line.rfind('"');
    if (a == std::string::npos || b == std::string::npos || b <= a) return false;
    out = unescape_po(line.substr(a + 1, b - a - 1));
    return true;
}

} // namespace

bool LocStore::load_po(const std::string& lang_code, const std::string& asset_rel_path) {
    std::string text;
    if (!warlok::io::read_asset_text(asset_rel_path, text)) return false;

    auto& tbl = tables_[lang_code];
    std::istringstream ss(text);
    std::string line;
    std::string cur_id, cur_str;
    int state = 0; // 0=none, 1=msgid, 2=msgstr

    auto flush = [&]() {
        if (!cur_id.empty() && !cur_str.empty()) {
            tbl[cur_id] = cur_str;
        }
        cur_id.clear();
        cur_str.clear();
        state = 0;
    };

    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') {
            if (state == 2) flush();
            continue;
        }
        std::string q;
        if (line.rfind("msgid ", 0) == 0) {
            if (state == 2) flush();
            state = 1;
            if (extract_quoted(line, q)) cur_id = q;
        } else if (line.rfind("msgstr ", 0) == 0) {
            state = 2;
            if (extract_quoted(line, q)) cur_str = q;
        } else if (line[0] == '"') {
            if (extract_quoted(line, q)) {
                if (state == 1) cur_id += q;
                else if (state == 2) cur_str += q;
            }
        }
    }
    if (state == 2) flush();
    return !tbl.empty();
}

std::string LocStore::tr(const std::string& english) const {
    if (lang_ == "en" || lang_.empty()) return english;
    auto tit = tables_.find(lang_);
    if (tit == tables_.end()) return english;
    auto it = tit->second.find(english);
    return (it != tit->second.end() && !it->second.empty()) ? it->second : english;
}

} // namespace warlok::ui
