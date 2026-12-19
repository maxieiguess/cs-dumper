#include "Profiles.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace li {
namespace {

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool IsReserved(const std::string& name) {
    static const char* const kDevices[] = {"con", "prn", "aux", "nul", "com1", "com2", "com3", "com4", "com5",
                                           "com6", "com7", "com8", "com9", "lpt1", "lpt2", "lpt3", "lpt4", "lpt5",
                                           "lpt6", "lpt7", "lpt8", "lpt9", "hotkeys"};
    // Windows treats "NUL.txt" as the device too, so only the part before the first dot counts.
    const std::string stem = Lower(name.substr(0, name.find('.')));
    return std::any_of(std::begin(kDevices), std::end(kDevices), [&](const char* d) { return stem == d; });
}

}  // namespace

ProfileStore::ProfileStore(std::filesystem::path dir) : dir_(std::move(dir)) {
    std::ifstream in(dir_ / "hotkeys.json", std::ios::binary);
    if (!in) return;
    std::ostringstream ss;
    ss << in.rdbuf();
    const nlohmann::json j = nlohmann::json::parse(ss.str(), nullptr, false);
    if (j.is_discarded() || !j.is_object()) return;
    for (auto it = j.begin(); it != j.end(); ++it) {
        if (!it.value().is_number_integer()) continue;
        const long long vk = it.value().get<long long>();
        if (vk > 0 && vk < 256) keys_[it.key()] = static_cast<int>(vk);
    }
}

std::string ProfileStore::SanitizeName(const std::string& raw) {
    std::string out;
    for (char c : raw) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (std::isalnum(u) || c == ' ' || c == '-' || c == '_' || c == '.') out += c;
    }
    const auto first = out.find_first_not_of(" .");
    if (first == std::string::npos) return {};
    const auto last = out.find_last_not_of(" .");  // a trailing dot or space is not a valid Windows file name
    out = out.substr(first, last - first + 1);
    if (out.size() > 40) out.resize(40);
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    if (out.empty() || IsReserved(out)) return {};
    return out;
}

std::filesystem::path ProfileStore::PathFor(const std::string& name) const { return dir_ / (name + ".json"); }

std::vector<std::string> ProfileStore::List() const {
    std::vector<std::string> names;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(dir_, ec)) {
        if (!entry.is_regular_file(ec) || entry.path().extension() != ".json") continue;
        const std::string stem = entry.path().stem().string();
        if (Lower(stem) == "hotkeys") continue;
        names.push_back(stem);
    }
    std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) { return Lower(a) < Lower(b); });
    return names;
}

bool ProfileStore::Save(const std::string& name, const Settings& s) const {
    const std::string clean = SanitizeName(name);
    if (clean.empty()) return false;
    return SaveSettings(s, PathFor(clean).wstring());
}

bool ProfileStore::Load(const std::string& name, Settings& out) const {
    const std::string clean = SanitizeName(name);
    if (clean.empty()) return false;
    Settings tmp = out;
    if (!LoadSettings(tmp, PathFor(clean).wstring())) return false;
    out = tmp;
    return true;
}

bool ProfileStore::Delete(const std::string& name) {
    const std::string clean = SanitizeName(name);
    if (clean.empty()) return false;
    std::error_code ec;
    const bool removed = std::filesystem::remove(PathFor(clean), ec) && !ec;
    if (removed && keys_.erase(clean) > 0) SaveKeys();
    return removed;
}

int ProfileStore::Hotkey(const std::string& name) const {
    const auto it = keys_.find(name);
    return it == keys_.end() ? 0 : it->second;
}

void ProfileStore::SetHotkey(const std::string& name, int vk) {
    const std::string clean = SanitizeName(name);
    if (clean.empty()) return;
    if (vk <= 0 || vk >= 256) keys_.erase(clean);
    else keys_[clean] = vk;
    SaveKeys();
}

void ProfileStore::SaveKeys() const {
    std::error_code ec;
    std::filesystem::create_directories(dir_, ec);
    nlohmann::json j = nlohmann::json::object();
    for (const auto& [name, vk] : keys_) j[name] = vk;
    std::ofstream out(dir_ / "hotkeys.json", std::ios::binary | std::ios::trunc);
    if (out) out << j.dump(2);
}

}  // namespace li
