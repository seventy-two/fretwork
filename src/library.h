// The tabs on this computer: Guitar Pro files under a few folders, for
// the open dialog's search.
#pragma once

#include <string>
#include <vector>

namespace fw {

struct TabFile {
    std::string path;  // UTF-8
    std::string name;  // the file name without its extension
    std::string folder;
    long long modified = 0;  // seconds since the epoch
};

// IsTabFile says whether a path has a Guitar Pro extension.
bool IsTabFile(const std::string& path);

// ScanTabs lists the tab files under dirs (a few levels down), sorted by name.
std::vector<TabFile> ScanTabs(const std::vector<std::string>& dirs);

// Matches says whether every word of a query is in a file's name or
// folder, case ignored. Score ranks matches: names starting with the
// query first.
bool Matches(const TabFile& f, const std::string& query);
int MatchScore(const TabFile& f, const std::string& query);

}  // namespace fw
