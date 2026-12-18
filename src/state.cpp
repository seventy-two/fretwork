#include "state.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>

#include "nlohmann/json.hpp"

namespace fw {

using nlohmann::json;
namespace fs = std::filesystem;

void State::Touch(const std::string& path) {
    recent.erase(std::remove(recent.begin(), recent.end(), path), recent.end());
    recent.insert(recent.begin(), path);
    if (recent.size() > 20) recent.resize(20);
    files[path].used = std::chrono::duration_cast<std::chrono::seconds>(
                           std::chrono::system_clock::now().time_since_epoch())
                           .count();
    // Keep the newest 300 files' settings.
    if (files.size() > 300) {
        std::vector<std::pair<long long, std::string>> byUse;
        for (const auto& [k, v] : files) byUse.push_back({v.used, k});
        std::sort(byUse.begin(), byUse.end());
        for (size_t i = 0; i + 300 < byUse.size(); i++) files.erase(byUse[i].second);
    }
}

State LoadState(const std::string& path) {
    State s;
    std::ifstream in(fs::u8path(path));
    if (!in) return s;
    json j = json::parse(in, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return s;
    s.theme = ThemeFromName(j.value("theme", "dark").c_str());
    s.zoom = std::clamp(j.value("zoom", 1.0f), 0.5f, 2.5f);
    s.metronome = j.value("metronome", false);
    s.countIn = j.value("countIn", false);
    s.mixerOpen = j.value("mixerOpen", false);
    s.highwayStyle = std::clamp(j.value("highwayStyle", j.value("fretboard", false) ? 1 : 0), 0, 2);
    s.highwayAhead = std::clamp(j.value("highwayAhead", 2.0f), 0.8f, 6.0f);
    s.scrollSpeed = std::clamp(j.value("scrollSpeed", 1.0f), 0.4f, 3.0f);
    s.highwayDepth = std::clamp(j.value("highwayDepth", 4.0f), 1.5f, 10.0f);
    s.highwayFlip = j.value("highwayFlip", false);
    s.highwayNotes = j.value("highwayNotes", false);
    s.drumsLeftHanded = j.value("drumsLeftHanded", false);
    s.drumsSplitKick = j.value("drumsSplitKick", false);
    s.drumsWidth = std::clamp(j.value("drumsWidth", 1.0f), 0.6f, 1.6f);
    if (j.contains("colours") && j["colours"].is_object())
        for (const auto& [key, v] : j["colours"].items())
            if (v.is_string()) s.colours[key] = v.get<std::string>();
    s.pianoInverse = j.value("pianoInverse", false);
    s.masterVolume = std::clamp(j.value("masterVolume", 0.9f), 0.0f, 1.0f);
    if (j.contains("recent") && j["recent"].is_array())
        for (const auto& r : j["recent"])
            if (r.is_string()) s.recent.push_back(r.get<std::string>());
    if (j.contains("window") && j["window"].is_object()) {
        const auto& w = j["window"];
        s.windowX = w.value("x", -1);
        s.windowY = w.value("y", -1);
        s.windowW = std::max(640, w.value("w", 1400));
        s.windowH = std::max(420, w.value("h", 900));
        s.maximised = w.value("maximised", false);
    }
    if (j.contains("files") && j["files"].is_object()) {
        for (const auto& [path, f] : j["files"].items()) {
            if (!f.is_object()) continue;
            FileState fs_;
            if (f.contains("tracks") && f["tracks"].is_array())
                for (const auto& t : f["tracks"]) {
                    if (!t.is_object()) continue;
                    ViewTrack v;
                    v.track = t.value("t", 0);
                    v.standard = t.value("std", true);
                    v.tab = t.value("tab", true);
                    fs_.tracks.push_back(v);
                }
            fs_.horizontal = f.value("horizontal", false);
            fs_.highway = f.value("highway", false);
            fs_.highwayPair = std::clamp(f.value("highwayPair", 0), 0, 2);
            fs_.highwayTrack = std::max(-1, f.value("highwayTrack", -1));
            if (f.contains("mix") && f["mix"].is_object())
                for (const auto& [k, m] : f["mix"].items()) {
                    if (!m.is_object()) continue;
                    Mix mix;
                    mix.volume = m.value("v", 1.0f);
                    mix.pan = m.value("p", -1.0f);
                    mix.mute = m.value("m", false);
                    mix.solo = m.value("s", false);
                    fs_.mix[std::atoi(k.c_str())] = mix;
                }
            fs_.speed = std::clamp(f.value("speed", 1.0), 0.1, 2.0);
            fs_.hasLoop = f.value("hasLoop", false);
            fs_.loopFrom = f.value("loopFrom", 0);
            fs_.loopTo = f.value("loopTo", 0);
            fs_.looping = f.value("looping", false);
            fs_.transpose = std::clamp(f.value("transpose", 0), -12, 12);
            fs_.ramp = f.value("ramp", false);
            fs_.rampStart = std::clamp(f.value("rampStart", 0.6), 0.25, 1.5);
            fs_.rampStep = std::clamp(f.value("rampStep", 0.05), 0.01, 0.2);
            fs_.rampTarget = std::clamp(f.value("rampTarget", 1.0), 0.25, 1.5);
            fs_.scroll = f.value("scroll", 0.0f);
            fs_.savedAs = f.value("savedAs", std::string());
            fs_.used = f.value("used", 0LL);
            s.files[path] = fs_;
        }
    }
    return s;
}

void SaveState(const State& s, const std::string& path) {
    json j;
    j["theme"] = ThemeName(s.theme);
    j["zoom"] = s.zoom;
    j["metronome"] = s.metronome;
    j["countIn"] = s.countIn;
    j["mixerOpen"] = s.mixerOpen;
    j["highwayStyle"] = s.highwayStyle;
    j["highwayAhead"] = s.highwayAhead;
    j["scrollSpeed"] = s.scrollSpeed;
    j["highwayDepth"] = s.highwayDepth;
    j["highwayFlip"] = s.highwayFlip;
    j["highwayNotes"] = s.highwayNotes;
    j["drumsLeftHanded"] = s.drumsLeftHanded;
    j["drumsSplitKick"] = s.drumsSplitKick;
    j["drumsWidth"] = s.drumsWidth;
    j["colours"] = s.colours;
    j["pianoInverse"] = s.pianoInverse;
    j["masterVolume"] = s.masterVolume;
    j["recent"] = s.recent;
    j["window"] = {{"x", s.windowX}, {"y", s.windowY}, {"w", s.windowW}, {"h", s.windowH}, {"maximised", s.maximised}};
    json files = json::object();
    for (const auto& [p, f] : s.files) {
        json jf;
        json tracks = json::array();
        for (const auto& v : f.tracks) tracks.push_back({{"t", v.track}, {"std", v.standard}, {"tab", v.tab}});
        jf["tracks"] = tracks;
        jf["horizontal"] = f.horizontal;
        jf["highway"] = f.highway;
        jf["highwayPair"] = f.highwayPair;
        jf["highwayTrack"] = f.highwayTrack;
        json mix = json::object();
        for (const auto& [t, m] : f.mix) mix[std::to_string(t)] = {{"v", m.volume}, {"p", m.pan}, {"m", m.mute}, {"s", m.solo}};
        jf["mix"] = mix;
        jf["speed"] = f.speed;
        jf["hasLoop"] = f.hasLoop;
        jf["loopFrom"] = f.loopFrom;
        jf["loopTo"] = f.loopTo;
        jf["looping"] = f.looping;
        jf["transpose"] = f.transpose;
        jf["ramp"] = f.ramp;
        jf["rampStart"] = f.rampStart;
        jf["rampStep"] = f.rampStep;
        jf["rampTarget"] = f.rampTarget;
        jf["scroll"] = f.scroll;
        if (!f.savedAs.empty()) jf["savedAs"] = f.savedAs;
        jf["used"] = f.used;
        files[p] = jf;
    }
    j["files"] = files;
    std::error_code ec;
    fs::create_directories(fs::u8path(path).parent_path(), ec);
    // Written beside and moved into place, so a crash can't leave half a file.
    std::string tmp = path + ".tmp";
    {
        std::ofstream out(fs::u8path(tmp), std::ios::binary);
        out << j.dump(1);
        if (!out) return;
    }
    fs::rename(fs::u8path(tmp), fs::u8path(path), ec);
}

}  // namespace fw
