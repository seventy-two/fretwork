// Tests for the settings file: a value of the wrong kind, a file that
// isn't JSON, or one from before settings had a version never stops the
// app; what it can read, it keeps. And for two things the settings set:
// the library's folders, and the sound delay's sums (delay.h).
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "delay.h"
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

bool near(double a, double b, double by = 1e-6) { return std::fabs(a - b) <= by; }

void testDelaySetting() {
    // Kept to its range; the wrong kind is none.
    for (const auto& [text, want] : std::vector<std::pair<const char*, int>>{
             {R"({"audioDelay":180})", 180}, {R"({"audioDelay":-500})", kDelayMin}, {R"({"audioDelay":9999})", kDelayMax},
             {R"({"audioDelay":"late"})", 0}, {R"({})", 0}}) {
        const std::string p = writeTemp("delay", text);
        CHECK_EQ(LoadState(p).audioDelay, want);
        fs::remove(p);
    }
    State a;
    a.audioDelay = -40;
    const std::string p = (fs::temp_directory_path() / "shredline-test-delay-round.json").string();
    SaveState(a, p);
    CHECK_EQ(LoadState(p).audioDelay, -40);
    fs::remove(p);
}

void testLibraryFolders() {
    const std::vector<std::string> usual{"/home/me/Documents/guitar", "/home/me/Downloads"};
    // Not chosen: the usual ones, and nothing about them in the file.
    State a;
    CHECK(!a.libraryChosen && a.Library(usual) == usual);
    const std::string p = (fs::temp_directory_path() / "shredline-test-library.json").string();
    SaveState(a, p);
    {
        std::stringstream text;
        text << std::ifstream(p).rdbuf();
        CHECK(text.str().find("libraryDirs") == std::string::npos);
    }
    CHECK(!LoadState(p).libraryChosen);
    // Adding starts from the usual ones; the same folder isn't added
    // twice, however it's spelt.
    CHECK(a.AddLibraryDir("/mnt/tabs/", usual));
    CHECK(a.libraryChosen && a.libraryDirs.size() == 3 && a.libraryDirs[2] == "/mnt/tabs");
    CHECK(!a.AddLibraryDir("/mnt/tabs", usual) && !a.AddLibraryDir("/home/me/Downloads/", usual) && !a.AddLibraryDir("", usual));
    CHECK(a.libraryDirs.size() == 3);
    CHECK(a.AddLibraryDir("/", usual) && a.libraryDirs.back() == "/");
    // Chosen folders are kept, and read back.
    SaveState(a, p);
    State b = LoadState(p);
    CHECK(b.libraryChosen && b.libraryDirs == a.libraryDirs && b.Library(usual) == a.libraryDirs);
    // Taking folders out, down to none: none is a choice, not the usual ones.
    CHECK(!b.RemoveLibraryDir("/not/there", usual));
    for (const std::string& d : b.Library(usual)) CHECK(b.RemoveLibraryDir(d + (d == "/" ? "" : "/"), usual));
    CHECK(b.libraryChosen && b.libraryDirs.empty() && b.Library(usual).empty());
    SaveState(b, p);
    const State c = LoadState(p);
    CHECK(c.libraryChosen && c.Library(usual).empty());
    fs::remove(p);
    // Taking out a usual one before any is chosen leaves the other.
    State d;
    CHECK(d.RemoveLibraryDir("/home/me/Downloads", usual));
    CHECK(d.libraryChosen && d.libraryDirs.size() == 1 && d.libraryDirs[0] == usual[0]);
    // Odd entries are passed over; the wrong kind is no choice at all.
    const std::string odd = writeTemp("library-odd", R"({"libraryDirs":["/a",3,"",null,"/b"]})");
    const State e = LoadState(odd);
    CHECK(e.libraryChosen && e.libraryDirs == (std::vector<std::string>{"/a", "/b"}));
    fs::remove(odd);
    const std::string wrong = writeTemp("library-wrong", R"({"libraryDirs":"/a"})");
    CHECK(!LoadState(wrong).libraryChosen && LoadState(wrong).Library(usual) == usual);
    fs::remove(wrong);
}

// play runs a delay line for a stretch of frames at 60 a second, the
// player moving on evenly at speed, and returns what's shown at the end.
double play(DelayLine& line, double& now, double& pos, double seconds, double lag, double speed = 1) {
    double shown = pos;
    for (int f = 0; f < int(std::lround(seconds * 60)); f++) {
        now += 1.0 / 60;
        pos += speed / 60;
        shown = line.Shown(now, pos, lag, speed);
    }
    return shown;
}

void testDelayLine() {
    // Playing steadily: what's shown is behind the player by the lag, in
    // the song's seconds at the playing speed.
    {
        DelayLine line;
        double now = 100, pos = 5, shown = 0;
        shown = play(line, now, pos, 2, 0.3);
        CHECK(near(shown, pos - 0.3));
        DelayLine half;
        now = 0, pos = 5;
        shown = play(half, now, pos, 2, 0.3, 0.5);
        CHECK(near(shown, pos - 0.15));
    }
    // Just started: nothing has been heard yet, so the place stays where
    // playing began until the lag has passed, then moves off evenly.
    {
        DelayLine line;
        double now = 0, pos = 8, shown = 0;
        CHECK(near(line.Shown(now, pos, 0.25, 1), 8));
        shown = play(line, now, pos, 0.2, 0.25);
        CHECK(near(shown, 8));
        shown = play(line, now, pos, 0.1, 0.25);
        CHECK(near(shown, 8.05));
        shown = play(line, now, pos, 1, 0.25);
        CHECK(near(shown, pos - 0.25));
    }
    // No lag is the player's own place; a lag below nothing draws ahead.
    {
        DelayLine line;
        double now = 0, pos = 3, shown = 0;
        shown = play(line, now, pos, 1, 0);
        CHECK(near(shown, pos));
        shown = play(line, now, pos, 1, -0.1);
        CHECK(near(shown, pos + 0.1));
        shown = play(line, now, pos, 1, -0.1, 0.5);
        CHECK(near(shown, pos + 0.05));
    }
    // A jump (a seek): the old place carries on being shown until the lag
    // has passed, then the new one, with nothing drawn in between.
    {
        DelayLine line;
        double now = 0, pos = 1;
        play(line, now, pos, 1, 0.3);
        const double before = pos;
        pos = 40;
        for (int f = 0; f < 30; f++) {
            now += 1.0 / 60;
            pos += 1.0 / 60;
            const double shown = line.Shown(now, pos, 0.3, 1);
            // 18 frames of lag: the old place for 17, the new from the 19th.
            if (f < 17) CHECK(shown <= before + 1e-6 && shown > before - 0.31);
            else if (f > 18) CHECK(near(shown, pos - 0.3));
            CHECK(shown <= before + 1e-6 || shown >= 40);
        }
    }
    // A loop coming round: its end is shown out before its start is again.
    {
        DelayLine line;
        double now = 0, pos = 2;
        bool wentBack = false, between = false;
        double last = pos, most = pos;
        for (int f = 0; f < 600; f++) {
            now += 1.0 / 60;
            pos += 1.0 / 60;
            if (pos >= 4) pos -= 2;  // [2, 4) looped
            const double shown = line.Shown(now, pos, 0.2, 1);
            most = std::max(most, shown);
            if (shown < last - 1e-6) {
                wentBack = true;
                between |= !(last > 3.95 && shown < 2.05);  // only ever from the end to the start
            }
            last = shown;
        }
        CHECK(wentBack && !between);
        CHECK(most > 3.95 && most < 4 + 1e-6);
    }
    // The player moves a buffer at a time: what's shown never runs back,
    // and stays within a buffer of the even answer.
    {
        DelayLine line;
        double now = 0, last = 0;
        bool back = false, far = false;
        for (int f = 0; f < 300; f++) {
            now += 1.0 / 60;
            const double pos = std::floor(now / 0.05) * 0.05;  // 50 ms buffers
            const double shown = line.Shown(now, pos, 0.12, 1);
            back |= shown < last - 1e-9;
            far |= f > 30 && std::fabs(shown - (now - 0.12)) > 0.051;
            last = shown;
        }
        CHECK(!back && !far);
    }
    // After a gap in the asking (stopped, then playing again somewhere
    // else) it starts afresh.
    {
        DelayLine line;
        double now = 0, pos = 1;
        play(line, now, pos, 1, 0.3);
        now += 2;
        CHECK(near(line.Shown(now, 20, 0.3, 1), 20));
        CHECK(!line.Empty());
        line.Clear();
        CHECK(line.Empty() && near(line.At(5), 0));
    }
}

void testDelayByEar() {
    const double beat = 0.6;
    // The ball lands on each beat and is at its top half-way between.
    CHECK(near(Bounce(0, beat), 0) && near(Bounce(1.8, beat), 0) && near(Bounce(0.3, beat), 1) && near(Bounce(2.1, beat), 1));
    CHECK(near(Bounce(0.15, beat), Bounce(0.45, beat)) && Bounce(0.15, beat) > 0.7);
    CHECK(near(Bounce(-0.3, beat), 1) && near(Bounce(-0.6, beat), 0));
    // Taps a steady 200 ms after each click, whichever clicks they were.
    CHECK_EQ(TapDelay({0.2, 0.8, 1.4, 2.6, 6.2}, beat, kDelayMin, kDelayMax), 200);
    // A little either way averages out; the answer is to the nearest 5 ms.
    CHECK_EQ(TapDelay({0.17, 0.79, 1.43, 2.01}, beat, kDelayMin, kDelayMax), 200);
    CHECK_EQ(TapDelay({0.183, 0.783, 1.383, 1.983}, beat, kDelayMin, kDelayMax), 185);
    // Taps either side of the click are close to each other, not a beat apart.
    CHECK_EQ(TapDelay({0.59, 0.01, 1.19, 1.21}, beat, kDelayMin, kDelayMax), 0);
    // Just before each click is an early tap, as far as the range goes
    // back; beyond that it's a late one.
    CHECK_EQ(TapDelay({0.55, 1.15, 1.75, 2.35}, beat, kDelayMin, kDelayMax), -50);
    CHECK_EQ(TapDelay({0.45, 1.05, 1.65, 2.25}, beat, kDelayMin, kDelayMax), kDelayMax);
    CHECK_EQ(TapDelay({0.38, 0.98, 1.58, 2.18}, beat, kDelayMin, kDelayMax), 380);
    CHECK_EQ(TapDelay({}, beat, kDelayMin, kDelayMax), 0);
    // The range the delay can be set to fits within a beat of the test,
    // so each tap has one answer.
    CHECK((kDelayMax - kDelayMin) / 1000.0 <= beat);
}

}  // namespace

void testFlipEach() {
    // Once one flip for all three highway styles: an old file's starts
    // each of them; now each is kept on its own.
    std::string p = writeTemp("flip-old", R"({"highwayFlip":true})");
    State old = LoadState(p);
    fs::remove(p);
    for (int i = 0; i < kHighwayStyles; i++) CHECK(old.highwayFlip[i]);
    State a;
    a.highwayStyle = HighwayStyle::Scroll;
    a.Flip() = true;
    CHECK(!a.highwayFlip[int(HighwayStyle::Lanes)] && !a.highwayFlip[int(HighwayStyle::Fretboard)]);
    p = (fs::temp_directory_path() / "shredline-test-flip-round.json").string();
    SaveState(a, p);
    State b = LoadState(p);
    fs::remove(p);
    CHECK(!b.highwayFlip[0] && !b.highwayFlip[1] && b.highwayFlip[2]);
    b.highwayStyle = HighwayStyle::Fretboard;
    CHECK(!b.Flip());
}

void testFoundLyrics() {
    // Lyrics found for a file, and that they were looked for, are kept.
    State a;
    FileState& f = a.files["/songs/a.gp"];
    f.lyrics.id = 1162363;
    f.lyrics.artist = "DragonForce";
    f.lyrics.title = "E.P.M.";
    f.lyrics.plain = "In a lifetime of decay\nSudden cry";
    f.lyrics.synced = "[00:48.10] In a lifetime of decay";
    f.lyrics.track = 0;
    f.lyricsLooked = true;
    a.files["/songs/b.gp"];  // nothing found, never looked
    std::string p = (fs::temp_directory_path() / "shredline-test-lyrics.json").string();
    SaveState(a, p);
    State b = LoadState(p);
    fs::remove(p);
    const FileState& g = b.files["/songs/a.gp"];
    CHECK(g.lyricsLooked && g.lyrics.id == 1162363 && g.lyrics.artist == "DragonForce" && g.lyrics.title == "E.P.M.");
    CHECK(g.lyrics.plain == f.lyrics.plain && g.lyrics.synced == f.lyrics.synced && g.lyrics.track == 0);
    CHECK(!b.files["/songs/b.gp"].lyricsLooked && b.files["/songs/b.gp"].lyrics.Empty());
}

void testRecordingState() {
    // A file's recording and its sync points are kept.
    State a;
    FileState& f = a.files["/songs/a.gp"];
    f.recording = "/music/a.mp3";
    f.sync = {{0, 12.25}, {40, 98.5}};
    a.files["/songs/b.gp"];
    std::string p = (fs::temp_directory_path() / "shredline-test-recording.json").string();
    SaveState(a, p);
    State b = LoadState(p);
    fs::remove(p);
    const FileState& g = b.files["/songs/a.gp"];
    CHECK(g.recording == "/music/a.mp3");
    CHECK(g.sync.size() == 2 && g.sync[1].play == 40 && g.sync[1].rec == 98.5);
    CHECK(b.files["/songs/b.gp"].recording.empty() && b.files["/songs/b.gp"].sync.empty());
}

void RunStateTests() {
    testFoundLyrics();
    testRecordingState();
    testWrongKinds();
    testNotJson();
    testVersions();
    testDelaySetting();
    testFlipEach();
    testLibraryFolders();
    testDelayLine();
    testDelayByEar();
}
