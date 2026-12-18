#include "library.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <set>
#include <sstream>

namespace fw {

namespace fs = std::filesystem;

namespace {

std::string lower(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string u8(const fs::path& p) {
    auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

}  // namespace

bool IsTabFile(const std::string& path) {
    auto dot = path.rfind('.');
    if (dot == std::string::npos) return false;
    std::string ext = lower(path.substr(dot));
    return ext == ".gp" || ext == ".gp3" || ext == ".gp4" || ext == ".gp5" || ext == ".gpx" || ext == ".psarc" || ext == ".mid" || ext == ".midi";
}

std::vector<TabFile> ScanTabs(const std::vector<std::string>& dirs) {
    std::vector<TabFile> out;
    std::set<std::string> seen;  // a folder listed along with one it's inside gives each file once
    for (const auto& d : dirs) {
        std::error_code ec;
        fs::path root = fs::u8path(d);
        if (!fs::is_directory(root, ec)) continue;
        fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
        for (; !ec && it != end; it.increment(ec)) {
            if (it.depth() > 3) {
                it.disable_recursion_pending();
                continue;
            }
            const auto& p = it->path();
            if (!it->is_regular_file(ec)) continue;
            std::string path = u8(p);
            if (!IsTabFile(path) || !seen.insert(path).second) continue;
            TabFile f;
            f.path = path;
            f.name = u8(p.stem());
            f.folder = u8(p.parent_path().filename());
            auto t = fs::last_write_time(p, ec);
            if (!ec)
                f.modified = std::chrono::duration_cast<std::chrono::seconds>(t.time_since_epoch()).count();
            out.push_back(std::move(f));
        }
    }
    std::sort(out.begin(), out.end(), [](const TabFile& a, const TabFile& b) { return lower(a.name) < lower(b.name); });
    return out;
}

bool Matches(const TabFile& f, const std::string& query) {
    std::string hay = lower(f.name + " " + f.folder);
    std::istringstream in(lower(query));
    std::string word;
    while (in >> word)
        if (hay.find(word) == std::string::npos) return false;
    return true;
}

int MatchScore(const TabFile& f, const std::string& query) {
    std::string name = lower(f.name), q = lower(query);
    while (!q.empty() && q.back() == ' ') q.pop_back();
    if (!q.empty() && name.rfind(q, 0) == 0) return 0;
    if (!q.empty() && name.find(" - " + q) != std::string::npos) return 1;
    if (!q.empty() && name.find(q) != std::string::npos) return 2;
    return 3;
}

}  // namespace fw
