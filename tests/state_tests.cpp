// Tests for the settings file: a value of the wrong kind, a file that
// isn't JSON, or one from before settings had a version never stops the
// app; what it can read, it keeps.
#include <filesystem>
#include <fstream>
#include <string>

#include "state.h"
#include "tests.h"

using namespace fw;
namespace fs = std::filesystem;

namespace {

std::string writeTemp(const std::string& name, const std::string& text) {
    fs::path p = fs::temp_directory_path() / ("shredline-test-" + name + ".json");
    std::ofstream(p) << text;
    return p.string();
}

void testWrongKinds() {
    // Every kind wrong at once, beside some right ones.
    const std::string p = writeTemp("wrong",
        R"({"version":1,"zoom":"big","theme":7,"metronome":"yes","highwayAhead":true,"drumsWidth":1.4,)"
        R"("recent":["a.gp",3,"b.gp"],"colours":{"hand0":"#FF0000","hand1":5},"window":"wide",)"
        R"("files":{"x.gp":{"speed":"slow","transpose":2,"tracks":[{"t":"one"},{"t":1}],"mix":{"0":{"v":"loud","m":true}}},"y.gp":4}})");
    const State s = LoadState(p);
    CHECK(s.zoom == 1.0f && s.metronome == false && s.highwayAhead == 2.0f);
    CHECK(s.drumsWidth == 1.4f);
    CHECK(s.recent.size() == 2 && s.recent[1] == "b.gp");
    CHECK(s.colours.size() == 1 && s.colours.at("hand0") == "#FF0000");
    CHECK(s.windowW == 1400);
    CHECK(s.files.size() == 1 && s.files.count("x.gp"));
    const FileState& f = s.files.at("x.gp");
    CHECK(f.speed == 1.0 && f.transpose == 2);
    CHECK(f.tracks.size() == 2 && f.tracks[0].track == 0 && f.tracks[1].track == 1);
    CHECK(f.mix.at(0).volume == 1.0f && f.mix.at(0).mute);
    fs::remove(p);
}

void testNotJson() {
    for (const char* text : {"", "{", "[1,2]", "null", "\"state\""}) {
        const std::string p = writeTemp("bad", text);
        const State s = LoadState(p);
        CHECK(s.zoom == 1.0f && s.recent.empty() && s.version == kStateVersion);
        fs::remove(p);
    }
    CHECK(LoadState("/no/such/shredline/state.json").version == kStateVersion);
}

void testVersions() {
    // Before versions: version 0, and its old key still understood.
    const std::string old = writeTemp("old", R"({"fretboard":true,"theme":"oled"})");
    const State s = LoadState(old);
    CHECK(s.version == 0 && s.highwayStyle == HighwayStyle::Fretboard && s.theme == Theme::Oled);
    fs::remove(old);
    // Saved, it's the current version, and reads back the same.
    State a;
    a.zoom = 1.5f;
    a.drumsWidth = 0.8f;
    a.colours["string2"] = "#123456";
    a.recent = {"one.gp", "two.gp"};
    a.files["one.gp"].speed = 0.75;
    a.files["one.gp"].transpose = -3;
    const std::string p = (fs::temp_directory_path() / "shredline-test-round.json").string();
    SaveState(a, p);
    const State b = LoadState(p);
    CHECK(b.version == kStateVersion);
    CHECK(b.zoom == 1.5f && b.drumsWidth == 0.8f && b.colours == a.colours && b.recent == a.recent);
    CHECK(b.files.count("one.gp") && b.files.at("one.gp").speed == 0.75 && b.files.at("one.gp").transpose == -3);
    fs::remove(p);
}

}  // namespace

void RunStateTests() {
    testWrongKinds();
    testNotJson();
    testVersions();
}
