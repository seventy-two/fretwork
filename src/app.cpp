#include "app.h"
#include "wem.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>

#include "gp.h"
#include "fx.h"
#include "gpwrite.h"
#include "highwayview.h"
#include "pianoview.h"
#include "drumview.h"
#include "colours.h"
#include "version.h"
#include "imgui_internal.h"

// The Bravura music font, from bravura_data.cpp.
extern const unsigned char kBravura[];
extern const size_t kBravuraSize;

namespace fw {

namespace fs = std::filesystem;

namespace {

constexpr float kTitleH = 36, kToolbarH = 46, kStatusH = 26, kMixerW = 330;
// How long a typed digit waits for a second one (1 then 2 is fret 12), in seconds.
constexpr double kDigitWait = 0.9;
// Score fonts are baked large and drawn smaller, so zooming stays sharp.
constexpr float kScoreFontBake = 26, kMusicBake = 170;

std::string u8(const fs::path& p) {
    auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

bool readFile(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream in(fs::u8path(path), std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

bool writeFile(const std::string& path, const std::vector<uint8_t>& data) {
    std::string tmp = path + ".shredline-tmp";
    {
        std::ofstream out(fs::u8path(tmp), std::ios::binary);
        out.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
        out.close();  // so a write that fails as it's flushed counts too
        std::error_code ec;
        if (!out) {
            fs::remove(fs::u8path(tmp), ec);
            return false;
        }
    }
    std::error_code ec;
    fs::rename(fs::u8path(tmp), fs::u8path(path), ec);
    if (ec) fs::remove(fs::u8path(tmp), ec);
    return !ec;
}

std::string clock(double sec) {
    if (sec < 0) sec = 0;
    int s = int(sec);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%d:%02d", s / 60, s % 60);
    return buf;
}

std::string lowerExt(const std::string& path) {
    std::string e = u8(fs::u8path(path).extension());
    for (auto& c : e) c = char(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

std::string tuningText(const Staff& st) {
    // One kind of accidental for the lot: sharps when the lowest string is
    // a C#, F# or G# (drop tunings), else flats (Eb standard and the like).
    static const char* sharps[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    static const char* flats[] = {"C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B"};
    bool sharp = false;
    if (!st.tuning.empty()) {
        int low = ((*std::min_element(st.tuning.begin(), st.tuning.end()) % 12) + 12) % 12;
        sharp = low == 1 || low == 6 || low == 8;
    }
    std::string out;
    for (auto it = st.tuning.rbegin(); it != st.tuning.rend(); ++it)
        out += std::string(out.empty() ? "" : " ") + (sharp ? sharps : flats)[((*it % 12) + 12) % 12];
    return out;
}



const char* instrumentName(int program) {
    static const char* names[] = {
        "Acoustic Grand Piano", "Bright Piano", "Electric Grand", "Honky-tonk", "Electric Piano 1", "Electric Piano 2",
        "Harpsichord", "Clavinet", "Celesta", "Glockenspiel", "Music Box", "Vibraphone", "Marimba", "Xylophone",
        "Tubular Bells", "Dulcimer", "Drawbar Organ", "Percussive Organ", "Rock Organ", "Church Organ", "Reed Organ",
        "Accordion", "Harmonica", "Tango Accordion", "Nylon Guitar", "Steel Guitar", "Jazz Guitar", "Clean Guitar",
        "Muted Guitar", "Overdriven Guitar", "Distortion Guitar", "Guitar Harmonics", "Acoustic Bass", "Fingered Bass",
        "Picked Bass", "Fretless Bass", "Slap Bass 1", "Slap Bass 2", "Synth Bass 1", "Synth Bass 2", "Violin", "Viola",
        "Cello", "Contrabass", "Tremolo Strings", "Pizzicato Strings", "Harp", "Timpani", "Strings", "Slow Strings",
        "Synth Strings 1", "Synth Strings 2", "Choir Aahs", "Voice Oohs", "Synth Voice", "Orchestra Hit", "Trumpet",
        "Trombone", "Tuba", "Muted Trumpet", "French Horn", "Brass Section", "Synth Brass 1", "Synth Brass 2",
        "Soprano Sax", "Alto Sax", "Tenor Sax", "Baritone Sax", "Oboe", "English Horn", "Bassoon", "Clarinet", "Piccolo",
        "Flute", "Recorder", "Pan Flute", "Blown Bottle", "Shakuhachi", "Whistle", "Ocarina", "Square Lead", "Saw Lead",
        "Calliope Lead", "Chiff Lead", "Charang", "Voice Lead", "Fifths Lead", "Bass Lead", "New Age Pad", "Warm Pad",
        "Polysynth", "Choir Pad", "Bowed Pad", "Metallic Pad", "Halo Pad", "Sweep Pad", "Rain", "Soundtrack", "Crystal",
        "Atmosphere", "Brightness", "Goblins", "Echoes", "Sci-fi", "Sitar", "Banjo", "Shamisen", "Koto", "Kalimba",
        "Bagpipe", "Fiddle", "Shanai", "Tinkle Bell", "Agogo", "Steel Drums", "Woodblock", "Taiko Drum", "Melodic Tom",
        "Synth Drum", "Reverse Cymbal", "Fret Noise", "Breath Noise", "Seashore", "Bird Tweet", "Telephone",
        "Helicopter", "Applause", "Gunshot"};
    return program >= 0 && program < 128 ? names[program] : "";
}

// mix4 is a colour a part of the way from a to b.
ImVec4 mix4(ImVec4 a, ImVec4 b, float t) {
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}

ImVec4 trackColour(const Track& t) {
    return ImVec4(float(t.color >> 16 & 255) / 255.0f, float(t.color >> 8 & 255) / 255.0f, float(t.color & 255) / 255.0f, 1);
}

}  // namespace

App::App(Platform* p) : plat_(p) {
    {
        // Settings from when this was Fretwork come along once.
        std::error_code ec;
        fs::path now = fs::u8path(plat_->ConfigDir()), old = fs::u8path(plat_->OldConfigDir());
        if (!old.empty() && !fs::exists(now, ec) && fs::exists(old / "state.json", ec)) {
            fs::create_directories(now, ec);
            fs::copy(old, now, fs::copy_options::recursive | fs::copy_options::skip_existing, ec);
        }
    }
    statePath_ = u8(fs::u8path(plat_->ConfigDir()) / "state.json");
    state_ = LoadState(statePath_);
    std::string err;
    const auto& sf = plat_->SoundFont();
    if (plat_->Audio()) {
        audio_ = player_.Open(sf.data(), sf.size(), err);
        if (!audio_) message("No sound: " + err, true);
    } else {
        player_.OpenOffline(sf.data(), sf.size());
    }
    player_.SetClick(state_.metronome);
    player_.SetCountIn(state_.countIn);
    player_.SetMasterVolume(state_.masterVolume);
    Rescan();
    setTitle();
}

void App::Rescan() {
    auto dirs = plat_->LibraryDirs();
#ifdef __EMSCRIPTEN__
    // No threads in the browser: scanned on the frame after (a few files).
    scan_ = std::async(std::launch::deferred, [dirs] { return ScanTabs(dirs); });
#else
    scan_ = std::async(std::launch::async, [dirs] { return ScanTabs(dirs); });
#endif
    scanned_ = false;
}

App::~App() {
    storeFileState();
    SaveSettings();
}

void App::SaveSettings() {
    storeFileState();
    SaveState(state_, statePath_);
}

void App::SetScale(float s) {
    if (s <= 0) s = 1;
    if (std::fabs(s - scale_) > 0.001f) {
        scale_ = s;
        fontsDirty_ = true;
        layoutDirty_ = true;
    }
}

void App::ReloadFonts() {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();
    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.OversampleV = 1;
    static const ImWchar ranges[] = {0x0020, 0x00FF, 0x0100, 0x024F, 0x0370, 0x03FF, 0x0400, 0x04FF, 0x2000, 0x206F,
                                     0x2190, 0x21FF, 0x2200, 0x22FF, 0x2669, 0x266F, 0};
    std::string regular = plat_->FontFile(false), bold = plat_->FontFile(true);
    auto load = [&](const std::string& file, float size) -> ImFont* {
        ImFont* f = nullptr;
        if (!file.empty() && fs::exists(fs::u8path(file))) f = io.Fonts->AddFontFromFileTTF(file.c_str(), size, &cfg, ranges);
        if (!f) {
            ImFontConfig d;
            d.SizePixels = size;
            f = io.Fonts->AddFontDefault(&d);
        }
        // Symbols the main font may lack (Segoe UI has no ♩) come from
        // the system's symbol font, merged in.
        std::string sym = plat_->SymbolFontFile();
        if (!sym.empty() && fs::exists(fs::u8path(sym))) {
            static const ImWchar symRanges[] = {0x2190, 0x21FF, 0x2669, 0x266F, 0};
            ImFontConfig mcfg = cfg;
            mcfg.MergeMode = true;
            io.Fonts->AddFontFromFileTTF(sym.c_str(), size, &mcfg, symRanges);
        }
        return f;
    };
    ui_ = load(regular, std::round(15 * scale_));
    bold_ = load(bold.empty() ? regular : bold, std::round(15 * scale_));
    title_ = load(bold.empty() ? regular : bold, std::round(24 * scale_));
    scoreFont_ = load(regular, kScoreFontBake * std::max(1.0f, scale_));
    scoreBold_ = load(bold.empty() ? regular : bold, kScoreFontBake * std::max(1.0f, scale_));
    {
        // Only what a note can say (digits, x, brackets), so a big size
        // costs little atlas.
        static const ImWchar digits[] = {0x0020, 0x007E, 0};
        ImFontConfig hc;
        hc.OversampleH = 1;
        hc.OversampleV = 1;
        std::string f = bold.empty() ? regular : bold;
        float size = std::round(72 * std::max(1.0f, scale_));
        const auto& face = plat_->HighwayFont();
        highwaySmall_ = nullptr;
        if (!face.empty()) {
            hc.FontDataOwnedByAtlas = false;
            highwayFont_ = io.Fonts->AddFontFromMemoryTTF(const_cast<uint8_t*>(face.data()), int(face.size()), size, &hc, digits);
            // The same face small, for gems far off and the fret numbers,
            // so the numbers don't change typeface as they come near.
            highwaySmall_ = io.Fonts->AddFontFromMemoryTTF(const_cast<uint8_t*>(face.data()), int(face.size()),
                                                           kScoreFontBake * std::max(1.0f, scale_), &hc, digits);
        } else
            highwayFont_ = !f.empty() && fs::exists(fs::u8path(f)) ? io.Fonts->AddFontFromFileTTF(f.c_str(), size, &hc, digits) : nullptr;
    }
    ImFontConfig mc;
    mc.FontDataOwnedByAtlas = false;
    mc.OversampleH = 1;
    mc.OversampleV = 1;
    static const ImWchar musicRanges[] = {0xE030, 0xE0FF, 0xE1D0, 0xE1EF, 0xE220, 0xE26F, 0xE4A0, 0xE4FF,
                                          0xE520, 0xE54F, 0xE566, 0xE567, 0xE610, 0xE62F, 0};
    music_ = io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(kBravura), int(kBravuraSize), kMusicBake, &mc,
                                            musicRanges);
    io.Fonts->Build();
    io.FontDefault = ui_;
    fontsDirty_ = false;
    appliedScale_ = 0;  // restyle at the new scale
}

bool App::InCaption(float x, float y) const {
    return y < captionH_ && x < captionButtonsX_ && !ImGui::IsAnyItemHovered();
}

bool App::Animating() const {
    return player_.Playing() || dragging_ || moving_ || (now_ - toastAt_ < 4.5) || (scan_.valid() && !scanned_);
}

void App::message(const std::string& text, bool error) {
    toast_ = text;
    toastError_ = error;
    toastAt_ = now_;
}

void App::setTitle() {
    std::string t = "Shredline";
    if (loaded_) {
        std::string name = score_.title.empty() ? u8(fs::u8path(path_).stem()) : score_.title;
        if (!score_.artist.empty()) name = score_.artist + " \xE2\x80\x93 " + name;
        t = (modified() ? "\xE2\x80\xA2 " : "") + name + " \xE2\x80\x94 Shredline";
    }
    plat_->SetTitle(t);
}

// --- opening and saving ---

void App::loadRecording() {
    player_.SetRecording(nullptr, Player::kRate, 0);
    if (!score_.recording || score_.recording->wem.empty()) return;
    WemAudio a;
    std::string err;
    if (!DecodeWem(score_.recording->wem, plat_->WemCodebooks(), a, err) || a.channels < 1 || a.pcm.empty()) {
        message("Couldn't play this song's recording: " + (err.empty() ? std::string("no audio") : err), true);
        return;
    }
    std::vector<int16_t> stereo;
    if (a.channels == 2) stereo = std::move(a.pcm);
    else {
        // Mono doubled, or the first two of more.
        stereo.resize(a.Frames() * 2);
        for (size_t f = 0; f < a.Frames(); f++) {
            stereo[2 * f] = a.pcm[f * size_t(a.channels)];
            stereo[2 * f + 1] = a.pcm[f * size_t(a.channels) + (a.channels > 1 ? 1 : 0)];
        }
    }
    auto pcm = std::make_shared<const std::vector<int16_t>>(Resample(stereo, a.rate, Player::kRate));
    player_.SetRecording(pcm, Player::kRate, score_.recording->offset);
}

bool App::Open(const std::string& path, const StartAt& at) {
    if (loaded_ && modified()) {
        after_ = After::Open;
        afterPath_ = path;
        savePromptRequested_ = true;
        return false;
    }
    std::vector<uint8_t> bytes;
    if (!readFile(path, bytes)) {
        message("Couldn't read " + u8(fs::u8path(path).filename()), true);
        return false;
    }
    Score s;
    try {
        s = LoadScore(bytes);
    } catch (const std::exception& e) {
        message(u8(fs::u8path(path).filename()) + ": " + e.what(), true);
        return false;
    }
    if (s.tracks.empty() || s.masterBars.empty()) {
        message(u8(fs::u8path(path).filename()) + " has no music in it", true);
        return false;
    }
    storeFileState();
    player_.Pause();
    score_ = std::move(s);
    bytes_ = std::move(bytes);
    loadRecording();
    path_ = path;
    loaded_ = true;
    hist_.Clear();
    savedVersion_ = hist_.Version();
    caret_ = Caret();
    editMode_ = false;
    vs_ = ViewState();
    vs_.badBars = BadBars(score_);
    state_.Touch(path_);
    restoreFileState(at);
    loadSequence(false);
    layoutDirty_ = true;
    setTitle();
    SaveSettings();
    // Edits to a .gp3–5 or .gpx were saved as a .gp beside it: say so, as
    // this is the unedited original.
    if (!view_.savedAs.empty()) {
        std::error_code ec;
        if (fs::exists(fs::u8path(view_.savedAs), ec))
            message("This is the original; your edits are in " + u8(fs::u8path(view_.savedAs).filename()));
    }
    return true;
}

void App::Drop(const std::vector<std::string>& paths) {
    for (const auto& p : paths)
        if (IsTabFile(p)) {
            Open(p);
            return;
        }
    if (!paths.empty()) message("Shredline can't open that: it reads tabs, MIDI and Rocksmith files", true);
}

void App::defaultTracks(int track) {
    view_.tracks.clear();
    const Track& t = score_.tracks[size_t(track)];
    ViewTrack v;
    v.track = track;
    v.standard = t.Percussion() || t.Main().tuning.empty() || (t.Main().showStandard && !t.Main().showTab);
    v.tab = !v.standard || t.Main().showTab;
    if (t.Main().showStandard && t.Main().showTab) v.standard = v.tab = true;
    view_.tracks.push_back(v);
}

void App::restoreFileState(const StartAt& at) {
    auto it = state_.files.find(path_);
    view_ = it != state_.files.end() ? it->second : FileState();
    // A song with its recording starts with the recording alone (the
    // first time it has one): the tracks are there to solo or unmute.
    if (player_.HasRecording() && !view_.mix.count(-1)) {
        view_.mix[-1] = Mix();
        for (size_t t = 0; t < score_.tracks.size(); t++) view_.mix[int(t)].mute = true;
    }
    // Drop tracks the file no longer has.
    view_.tracks.erase(std::remove_if(view_.tracks.begin(), view_.tracks.end(),
                                      [&](const ViewTrack& v) { return v.track < 0 || v.track >= int(score_.tracks.size()); }),
                       view_.tracks.end());
    if (at.track > 0 && at.track <= int(score_.tracks.size())) defaultTracks(at.track - 1);
    if (view_.tracks.empty()) defaultTracks(0);
    speed_ = view_.speed;
    player_.SetSpeed(speed_);
    transpose_ = view_.transpose;
    player_.SetTranspose(transpose_);
    rampOn_ = view_.ramp;
    rampStart_ = view_.rampStart;
    rampStep_ = view_.rampStep;
    rampTarget_ = view_.rampTarget;
    loop_ = view_.looping;
    vs_.hasSelection = view_.hasLoop && view_.loopTo > view_.loopFrom;
    vs_.selFrom = view_.loopFrom;
    vs_.selTo = view_.loopTo;
    int total = score_.masterBars.back().start + score_.masterBars.back().Duration();
    if (vs_.selTo > total) vs_.hasSelection = false;
    wantScrollY_ = view_.scroll;
    caret_.track = view_.tracks[0].track;
    if (at.loopFrom > 0 && at.loopTo >= at.loopFrom && at.loopTo <= score_.Bars()) {
        const auto& a = score_.masterBars[size_t(at.loopFrom - 1)];
        const auto& b = score_.masterBars[size_t(at.loopTo - 1)];
        setSelection(a.start, b.start + b.Duration());
        loop_ = true;
    }
    if (at.bar > 0 && at.bar <= score_.Bars()) {
        caret_.bar = at.bar - 1;
        wantScrollY_ = -1;
        followSystem_ = -2;  // scroll to it once laid out
    }
}

void App::storeFileState() {
    if (!loaded_) return;
    view_.speed = speed_;
    view_.looping = loop_;
    view_.transpose = transpose_;
    view_.ramp = rampOn_;
    view_.rampStart = rampStart_;
    view_.rampStep = rampStep_;
    view_.rampTarget = rampTarget_;
    view_.hasLoop = vs_.hasSelection;
    view_.loopFrom = vs_.selFrom;
    view_.loopTo = vs_.selTo;
    view_.scroll = scoreScrollY_;
    view_.used = state_.files[path_].used;
    state_.files[path_] = view_;
}

std::string App::savePath() const {
    fs::path p = fs::u8path(path_);
    if (lowerExt(path_) == ".gp") return path_;
    fs::path out = p;
    out.replace_extension(".gp");
    std::error_code ec;
    if (fs::exists(out, ec)) out = p.parent_path() / fs::u8path(u8(p.stem()) + " (edited).gp");
    return u8(out);
}

bool App::save() {
    if (!loaded_) return false;
    std::string out = savePath();
    std::vector<uint8_t> data = WriteGp(score_, &bytes_);
    if (data.empty()) {
        message("Couldn't write the file", true);
        return false;
    }
    std::error_code ec;
    // Nothing is written over without a copy of how it was first: the
    // original .gp, or an edited copy saved in an earlier session.
    if (fs::exists(fs::u8path(out), ec)) {
        std::string bak = out + ".bak";
        if (!fs::exists(fs::u8path(bak), ec) && !fs::copy_file(fs::u8path(out), fs::u8path(bak), ec)) {
            message("Couldn't back up " + u8(fs::u8path(out).filename()) + ", so it wasn't saved", true);
            return false;
        }
    }
    if (!writeFile(out, data)) {
        message("Couldn't save " + u8(fs::u8path(out).filename()), true);
        return false;
    }
    bool moved = out != path_;
    if (moved) {
        // From now on this is the file: carry the view over to it, and
        // remember on the original where its edits went.
        storeFileState();
        state_.files[path_].savedAs = out;
        state_.files[out] = state_.files[path_];
        state_.files[out].savedAs.clear();
        view_.savedAs.clear();
        path_ = out;
        state_.Touch(path_);
    }
    bytes_ = data;
    savedVersion_ = hist_.Version();
    plat_->Saved(out, data);
    message("Saved " + u8(fs::u8path(out).filename()));
    setTitle();
    return true;
}

void App::RequestClose() {
    if (loaded_ && modified()) {
        after_ = After::Quit;
        savePromptRequested_ = true;
        return;
    }
    SaveSettings();
    plat_->Quit();
}

// --- playing ---

// wantedOrder is the bars to play on their own: the selection, in written
// order, when the song never plays them in a row (two endings, say);
// otherwise none, and the whole song is played.
std::vector<BarPlay> App::wantedOrder() const {
    if (!vs_.hasSelection || vs_.selTo <= vs_.selFrom) return {};
    int barA = barOfTick(vs_.selFrom), barB = barOfTick(vs_.selTo - 1);
    const auto& order = songOrder_;
    for (size_t pb = 0; pb < order.size(); pb++) {
        if (order[pb].bar != barB) continue;
        for (size_t pa = pb + 1; pa-- > 0;) {
            int bar = order[pa].bar;
            if (bar < barA || bar > barB) break;
            if (bar == barA) return {};
        }
    }
    std::vector<BarPlay> out;
    for (int b = barA; b <= barB; b++) out.push_back({b, 0, 0});
    return out;
}

void App::loadSequence(bool keepPlace) {
    double pos = player_.Position();
    bool playing = player_.Playing();
    songOrder_ = PlayOrder(score_);
    selOrder_ = wantedOrder();
    seq_ = BuildSequence(score_, selOrder_.empty() ? nullptr : &selOrder_);
    seqStamp_++;
    if (keepPlace && playing) player_.Reload(seq_, std::min(pos, seq_.length));
    else player_.Load(seq_);
    applyMix();
    player_.SetTranspose(transpose_);
    player_.SetSpeed(speed_);
    applyRange();
    if (keepPlace) {
        if (!playing) player_.Seek(std::min(pos, seq_.length));
    } else if (vs_.hasSelection) {
        player_.Seek(secOfTick(vs_.selFrom));
    } else if (caret_.bar > 0) {
        seekTick(score_.masterBars[size_t(caret_.bar)].start);
    }
}

void App::applyMix() {
    for (size_t t = 0; t < score_.tracks.size(); t++) {
        auto it = view_.mix.find(int(t));
        player_.SetMix(int(t), it != view_.mix.end() ? it->second : Mix());
    }
    auto rec = view_.mix.find(-1);
    player_.SetRecordingMix(rec != view_.mix.end() ? rec->second : Mix());
}

int App::barOfTick(int tick) const {
    const auto& mbs = score_.masterBars;
    auto it = std::upper_bound(mbs.begin(), mbs.end(), tick, [](int t, const MasterBar& m) { return t < m.start; });
    return std::max(0, int(it - mbs.begin()) - 1);
}

double App::secOfTick(int tick) const {
    if (seq_.plays.empty()) return 0;
    int bar = barOfTick(tick);
    int from = std::max(0, seq_.PlayAt(player_.Position()));
    int play = seq_.FirstPlayOf(bar, vs_.hasSelection ? 0 : from);
    if (play < 0) play = seq_.FirstPlayOf(bar, 0);
    if (play < 0) return 0;
    return seq_.SecOf(play, tick - score_.masterBars[size_t(bar)].start);
}

void App::seekTick(int tick) { player_.Seek(secOfTick(tick)); }

// selectionSpan finds when the selection plays: a run of plays from bar
// A to bar B that stays inside A..B (so a repeat or jump in between
// doesn't drag other bars in), preferring the run the playhead is in.
// Falls back to bar A's first play and the next play of B after it.
bool App::selectionSpan(double& a, double& b) const {
    if (!vs_.hasSelection || vs_.selTo <= vs_.selFrom) return false;
    int barA = barOfTick(vs_.selFrom), barB = barOfTick(vs_.selTo - 1);
    int offA = vs_.selFrom - score_.masterBars[size_t(barA)].start;
    int offB = vs_.selTo - score_.masterBars[size_t(barB)].start;
    double pos = player_.Position();
    std::vector<std::pair<double, double>> runs;
    const int n = int(seq_.plays.size());
    for (int pb = 0; pb < n; pb++) {
        if (seq_.plays[size_t(pb)].bar != barB) continue;
        for (int pa = pb; pa >= 0; pa--) {
            int bar = seq_.plays[size_t(pa)].bar;
            if (bar < barA || bar > barB) break;
            if (bar == barA) {
                double x = seq_.SecOf(pa, offA), y = seq_.SecOf(pb, offB);
                if (y > x) runs.push_back({x, y});
                break;
            }
        }
    }
    for (const auto& r : runs)
        if (pos >= r.first - 1e-6 && pos < r.second) {
            a = r.first, b = r.second;
            return true;
        }
    if (!runs.empty()) {
        a = runs[0].first, b = runs[0].second;
        return true;
    }
    int playA = seq_.FirstPlayOf(barA, 0);
    int playB = playA >= 0 ? seq_.FirstPlayOf(barB, playA) : -1;
    if (playA < 0 || playB < 0) return false;
    a = seq_.SecOf(playA, offA), b = seq_.SecOf(playB, offB);
    return b > a;
}

// selectionStart is where playing starts again: the selection's start, or
// the song's.
double App::selectionStart() const {
    double a = 0, b = 0;
    return selectionSpan(a, b) ? a : 0;
}

void App::applyRange() {
    if (!loaded_) return;
    // A selection the song doesn't play in a row gets a sequence of its own.
    auto want = wantedOrder();
    auto bars = [](const std::vector<BarPlay>& o) {
        std::vector<int> b;
        for (const auto& p : o) b.push_back(p.bar);
        return b;
    };
    if (bars(want) != bars(selOrder_)) {
        bool playing = player_.Playing();
        selOrder_ = want;
        seq_ = BuildSequence(score_, selOrder_.empty() ? nullptr : &selOrder_);
        seqStamp_++;
        player_.Load(seq_);
        applyMix();
        player_.SetTranspose(transpose_);
        player_.SetSpeed(speed_);
        double a = 0, b = 0;
        player_.SetRange(0, 0, loop_);
        player_.Seek(selectionSpan(a, b) ? a : 0);
        if (playing) player_.Play();
    }
    double a = 0, b = 0;
    if (selectionSpan(a, b)) player_.SetRange(a, b, loop_);
    else player_.SetRange(0, 0, loop_);
}

void App::togglePlay() {
    if (!loaded_) return;
    if (player_.Playing()) {
        player_.Pause();
        return;
    }
    double a = 0, b = 0;
    if (selectionSpan(a, b)) {
        double pos = player_.Position();
        if (pos < a - 1e-6 || pos >= b - 1e-3) player_.Seek(a);
    } else if (player_.Position() >= seq_.length - 0.01) {
        player_.Seek(0);
    }
    lastLoops_ = 0;
    if (rampOn_ && loop_) {
        speed_ = rampStart_;
        player_.SetSpeed(speed_);
    }
    player_.Play();
}

void App::stop() {
    player_.Pause();
    player_.Seek(selectionStart());
    followSystem_ = -1;
    if (!vs_.hasSelection) wantScrollY_ = 0;
}

void App::speedRamp() {
    if (!rampOn_ || !player_.Playing()) return;
    int loops = player_.Loops();
    if (loops != lastLoops_) {
        lastLoops_ = loops;
        speed_ = std::min(rampTarget_, speed_ + rampStep_);
        player_.SetSpeed(speed_);
    }
}

void App::Advance(double dt) {
    if (audio_) return;
    unsigned frames = unsigned(std::min(dt, 0.25) * Player::kRate);
    static std::vector<float> buf;
    buf.resize(size_t(frames) * 2);
    if (frames) player_.Render(buf.data(), frames);
}

// --- selection and view ---

void App::setSelection(int from, int to) {
    if (to <= from) {
        clearSelection();
        return;
    }
    vs_.hasSelection = true;
    vs_.selFrom = from;
    vs_.selTo = to;
    applyRange();
}

void App::clearSelection() {
    vs_.hasSelection = false;
    applyRange();
}

void App::relayout(float width) {
    LayoutOptions o;
    o.tracks = view_.tracks;
    o.width = width;
    o.scale = state_.zoom * scale_;
    o.horizontal = view_.horizontal;
    layout_ = LayoutScore(score_, o);
    // Bars that don't add up, in the tracks shown.
    std::vector<int> shown;
    for (const auto& vt : view_.tracks) shown.push_back(vt.track);
    vs_.badBars = BadBars(score_, &shown);
    layoutWidth_ = width;
    layoutZoom_ = state_.zoom;
    layoutDirty_ = false;
}

float App::headerHeight() const {
    if (view_.horizontal) return 10 * scale_;
    float k = state_.zoom * scale_;
    float h = 22 * k;
    h += 34 * k;  // title
    if (!score_.subtitle.empty()) h += 20 * k;
    if (!score_.artist.empty() || !score_.album.empty()) h += 22 * k;
    if (loaded_ && !creditsText().empty()) h += 26 * k;
    return h + 10 * k;
}

void App::ensureVisible(int bar, bool center) {
    int si = layout_.SystemOf(bar);
    if (si < 0) return;
    const System& sys = layout_.systems[size_t(si)];
    float top = headerHeight() + sys.y, bottom = top + sys.height;
    if (view_.horizontal) {
        const BarBox* b = layout_.Box(bar);
        if (!b) return;
        if (b->x < scoreScrollX_ || b->x + b->w > scoreScrollX_ + scoreViewW_ || center)
            wantScrollX_ = std::max(0.0f, b->x - scoreViewW_ * 0.2f);
        return;
    }
    if (top < scoreScrollY_ || bottom > scoreScrollY_ + scoreViewH_ || center)
        wantScrollY_ = std::max(0.0f, top - std::min(scoreViewH_ * 0.15f, 60 * scale_));
}

// --- editing ---

bool App::edit(const std::function<bool()>& op) {
    hist_.Before(score_, caret_);
    bool ok = op();
    hist_.Commit(ok, caret_);
    if (ok) afterEdit();
    return ok;
}

void App::afterEdit() {
    vs_.badBars = BadBars(score_);
    layoutDirty_ = true;
    loadSequence(true);
    setTitle();
}

// --- the frame ---

void App::Frame() {
    now_ = ImGui::GetTime();
    moving_ = false;  // set again by whatever is still easing this frame
    if (appliedTheme_ != state_.theme || appliedScale_ != scale_) {
        ApplyStyle(state_.theme, scale_);
        appliedTheme_ = state_.theme;
        appliedScale_ = scale_;
    }
    if (scan_.valid() && !scanned_ && scan_.wait_for(std::chrono::seconds(0)) != std::future_status::timeout) {
        files_ = scan_.get();
        scanned_ = true;
    }
    speedRamp();
    keys();

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::Begin("Shredline", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(2);
    titleBar();
    toolbar();
    if (loaded_ && score_.Bars() > 1) overview();
    float bodyH = ImGui::GetContentRegionAvail().y - kStatusH * scale_;
    float mixerW = state_.mixerOpen && loaded_ ? kMixerW * scale_ : 0;
    float avail = ImGui::GetContentRegionAvail().x;
    // In a narrow window the mixer goes over the score rather than
    // squeezing it to a bar a line.
    bool overlay = mixerW > 0 && avail - mixerW < 640 * scale_;
    ImVec2 bodyAt = ImGui::GetCursorScreenPos();
    ImVec2 scoreSize(avail - (overlay ? 0 : mixerW), bodyH);
    if (loaded_ && view_.highway) highwayView(scoreSize);
    else if (loaded_) scoreView(scoreSize);
    else emptyState(scoreSize);
    if (mixerW > 0) {
        if (overlay) {
            mixerW = std::min(mixerW, avail);
            ImGui::SetCursorScreenPos(ImVec2(bodyAt.x + avail - mixerW, bodyAt.y));
            ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(bodyAt.x + avail - mixerW - 1, bodyAt.y), ImVec2(bodyAt.x + avail, bodyAt.y + bodyH),
                                                      U32(PaletteOf(state_.theme).border));
        } else {
            ImGui::SameLine(0, 0);
        }
        mixer(ImVec2(mixerW, bodyH));
        if (overlay) ImGui::SetCursorScreenPos(ImVec2(bodyAt.x, bodyAt.y + bodyH));
    }
    statusBar();
    ImGui::End();

    if (openRequested_) {
        ImGui::OpenPopup("Open a tab");
        openRequested_ = false;
        query_.clear();
        openSel_ = 0;
    }
    openDialog();
    if (savePromptRequested_) {
        ImGui::OpenPopup("Save changes?");
        savePromptRequested_ = false;
    }
    savePrompt();
    goToBar();
    if (helpRequested_) {
        ImGui::OpenPopup("Keyboard");
        helpRequested_ = false;
        helpOpenedFrame_ = ImGui::GetFrameCount();
    }
    helpSheet();
    toast();
}

// --- light, depth and motion ---

float App::ease(ImGuiID id, float target, float rate) {
    auto it = eased_.find(id);
    if (it == eased_.end()) {
        // First seen: where it's wanted, so nothing fades in just for
        // having been drawn.
        eased_[id] = target;
        return target;
    }
    float& v = it->second;
    float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.0f, 0.1f);
    v += (target - v) * std::min(1.0f, dt * rate);
    if (std::fabs(target - v) < 0.01f) v = target;
    else moving_ = true;
    return v;
}

void App::popupFade(const char* name) {
    // How far in it is: nothing while it's shut (popupClosed), then
    // popupBegun brings it up frame by frame.
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (0.25f + 0.75f * eased_[ImHashStr(name)]));
}

void App::popupClosed(const char* name) {
    ImGui::PopStyleVar();
    eased_[ImHashStr(name)] = 0;
}

void App::popupBegun(const char* name) {
    if (name) ease(ImHashStr(name), 1, 22);
    // A soft shadow round it, and a line of light along its top edge.
    const float k = scale_, fade = ImGui::GetStyle().Alpha;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 a = ImGui::GetWindowPos(), b(a.x + ImGui::GetWindowSize().x, a.y + ImGui::GetWindowSize().y);
    dl->PushClipRectFullScreen();
    fx::Shadow(dl, a, b, 30 * k, ShadowOf(state_.theme) * fade);
    dl->PopClipRect();
    if (state_.theme != Theme::Light) dl->AddLine(ImVec2(a.x + 1, a.y + 1.5f), ImVec2(b.x - 1, a.y + 1.5f), IM_COL32(255, 255, 255, int(16 * fade)), 1);
}

void App::floatFrame(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    const Palette& p = PaletteOf(state_.theme);
    const bool light = state_.theme == Theme::Light;
    fx::Shadow(dl, a, b, 9 * scale_, ShadowOf(state_.theme) * (light ? 0.5f : 0.4f));
    dl->AddRectFilled(a, b, U32(p.paper, 0.8f));
    fx::VGradient(dl, a, b, U32(light ? p.card : p.hover, light ? 0.9f : 0.42f), U32(p.frame, light ? 0.7f : 0.45f));
    dl->AddRect(a, b, U32(p.border, 0.85f), 0, 0, 1);
    if (!light) dl->AddLine(ImVec2(a.x + 1, a.y + 1.5f), ImVec2(b.x - 1, a.y + 1.5f), IM_COL32(255, 255, 255, state_.theme == Theme::Oled ? 10 : 15), 1);
}

void App::chromeShadow(ImDrawList* dl, ImVec2 at, ImVec2 size, bool right) {
    const float k = scale_, s = ShadowOf(state_.theme) * 0.55f;
    ImU32 dark = IM_COL32(0, 0, 0, int(255 * s)), none = IM_COL32(0, 0, 0, 0);
    fx::VGradient(dl, at, ImVec2(at.x + size.x, at.y + 9 * k), dark, none);
    if (right) fx::HGradient(dl, ImVec2(at.x + size.x - 12 * k, at.y), ImVec2(at.x + size.x, at.y + size.y), none, dark);
}

float App::keycaps(ImDrawList* dl, ImVec2 at, const char* keys, bool measure) {
    const Palette& p = PaletteOf(state_.theme);
    const float k = scale_, fade = ImGui::GetStyle().Alpha;
    const float fs = ImGui::GetFontSize(), h = fs + 6 * k, pad = 6 * k;
    // "Ctrl+L, F9" is two keys; "H S B V" and "+ / -" are a key each.
    float x = at.x;
    const char* s = keys;
    bool first = true;
    while (*s) {
        const char* e = s;
        bool comma = false;
        while (*e && *e != ' ' && !(e[0] == ',' && e[1] == ' ')) e++;
        const char* next = e;
        if (*next == ',') {
            comma = true;
            next += 2;
        } else if (*next == ' ') {
            next++;
            if (next[0] == '/' && next[1] == ' ') next += 2;
        }
        if (e > s) {
            if (!first) x += 4 * k;
            first = false;
            float w = std::max(ImGui::CalcTextSize(s, e).x + pad * 2, h);
            if (!measure) {
                ImVec2 a(std::round(x), std::round(at.y)), b(std::round(x + w), std::round(at.y + h));
                // A cap: lit from above, a darker foot under it.
                dl->AddRectFilled(ImVec2(a.x, a.y + 1), ImVec2(b.x, b.y + 1.5f * k), fx::Blend(U32(p.border, fade), IM_COL32(0, 0, 0, int(255 * fade)), state_.theme == Theme::Light ? 0.18f : 0.45f));
                fx::VGradient(dl, a, b, U32(p.hover, fade), U32(p.frame, fade));
                dl->AddRect(a, b, U32(p.border, fade), 0, 0, 1);
                dl->AddText(ImVec2(std::round(x + (w - ImGui::CalcTextSize(s, e).x) / 2), std::round(at.y + 3 * k)), U32(p.text, 0.92f * fade), s, e);
            }
            x += w;
            if (comma) x += 5 * k;
        }
        s = next;
    }
    return x - at.x;
}

bool App::stepButton(const char* id, bool plus, bool enabled, const char* tip) {
    const Palette& p = PaletteOf(state_.theme);
    const float k = scale_, fade = ImGui::GetStyle().Alpha, s = ImGui::GetFrameHeight();
    ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::BeginDisabled(!enabled);
    ImGui::PushItemFlag(ImGuiItemFlags_ButtonRepeat, true);  // held, it keeps stepping
    bool clicked = ImGui::InvisibleButton(id, ImVec2(s, s));
    ImGui::PopItemFlag();
    const bool hov = ImGui::IsItemHovered() && enabled, held = ImGui::IsItemActive() && enabled;
    const float lit = ease(ImGui::GetItemID(), hov ? 1.0f : 0.0f, 20);
    ImGui::EndDisabled();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 a(std::round(at.x), std::round(at.y)), b(a.x + std::round(s), a.y + std::round(s));
    // A small key: lit from above, brighter under the pointer.
    fx::VGradient(dl, a, b, fx::Blend(U32(p.frame, fade), U32(p.hover, fade), held ? 0.3f : 0.55f + 0.45f * lit), fx::Blend(U32(p.frame, fade), U32(p.hover, fade), held ? 0.6f : lit * 0.6f));
    dl->AddRect(a, b, fx::Blend(U32(p.border, fade), U32(p.muted, fade), lit * 0.5f), 0, 0, 1);
    // The sign, on whole pixels.
    const ImU32 col = enabled ? U32(p.text, (0.75f + 0.25f * lit) * fade) : U32(p.muted, 0.45f * fade);
    const float half = std::round(4.5f * k), t = std::max(1.0f, std::round(1.5f * k)), odd = float(int(t) & 1) / 2;
    ImVec2 c(std::floor((a.x + b.x) / 2) + odd, std::floor((a.y + b.y) / 2) + odd + (held ? std::round(k) : 0));
    dl->AddRectFilled(ImVec2(c.x - half, c.y - t / 2), ImVec2(c.x + half, c.y + t / 2), col);
    if (plus) dl->AddRectFilled(ImVec2(c.x - t / 2, c.y - half), ImVec2(c.x + t / 2, c.y + half), col);
    tooltip(tip);
    return clicked && enabled;
}

bool App::slider(const char* id, float* v, float lo, float hi, float width, ImU32 fill, float from) {
    const Palette& p = PaletteOf(state_.theme);
    const float k = scale_, h = ImGui::GetFrameHeight();
    ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, ImVec2(std::max(width, 20 * k), h));
    const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    const float grabW = 9 * k, run = std::max(1.0f, width - grabW);
    bool changed = false;
    // A double-click is the caller's (it resets the value): the drag
    // waits for the button to come up again.
    if (held && ImGui::GetIO().MouseClickedLastCount[0] < 2) {
        float t = std::clamp((ImGui::GetIO().MousePos.x - at.x - grabW / 2) / run, 0.0f, 1.0f);
        float nv = lo + (hi - lo) * t;
        if (nv != *v) {
            *v = nv;
            changed = true;
        }
    }
    const float lit = ease(ImGui::GetItemID(), hov || held ? 1.0f : 0.0f);
    const float t = std::clamp((*v - lo) / (hi - lo), 0.0f, 1.0f);
    const float y = std::round(at.y + h / 2), gx = std::round(at.x + t * run);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // The track, sunk a little; what's below the grab filled in.
    ImU32 track = fx::Blend(U32(p.frame), IM_COL32(0, 0, 0, 255), state_.theme == Theme::Light ? 0.08f : 0.3f);
    dl->AddRectFilled(ImVec2(at.x, y - 2 * k), ImVec2(at.x + width, y + 2 * k), track);
    if (std::isnan(from)) {
        if (gx > at.x) dl->AddRectFilled(ImVec2(at.x, y - 2 * k), ImVec2(gx + grabW / 2, y + 2 * k), fx::Fade(fill, 0.55f + 0.4f * lit));
    } else {
        // Filled out from a resting value (the middle of a pan), which
        // has a notch.
        const float f0 = std::round(at.x + std::clamp((from - lo) / (hi - lo), 0.0f, 1.0f) * run + grabW / 2), gc = gx + grabW / 2;
        dl->AddRectFilled(ImVec2(f0, y - 5 * k), ImVec2(f0 + 1, y + 5 * k), U32(p.muted, 0.7f));
        if (std::fabs(gc - f0) >= 1) dl->AddRectFilled(ImVec2(std::min(f0, gc), y - 2 * k), ImVec2(std::max(f0, gc), y + 2 * k), fx::Fade(fill, 0.55f + 0.4f * lit));
    }
    // The grab: a small raised bar.
    ImVec2 ga(gx, y - 8 * k), gb(gx + grabW, y + 8 * k);
    fx::Halo(dl, ga, gb, 5 * k, IM_COL32(0, 0, 0, int(255 * ShadowOf(state_.theme) * 0.6f)));
    ImU32 top = fx::Blend(U32(p.muted), U32(p.text), 0.55f + 0.45f * lit), foot = fx::Blend(U32(p.muted), U32(p.text), 0.2f + 0.45f * lit);
    if (state_.theme == Theme::Light) top = U32(p.card), foot = fx::Blend(U32(p.card), U32(p.border), 0.6f);
    fx::VGradient(dl, ga, gb, top, foot);
    if (state_.theme == Theme::Light) dl->AddRect(ga, gb, fx::Blend(U32(p.staff), U32(p.accent), held ? 1.0f : lit * 0.6f), 0, 0, 1);
    else if (held) dl->AddRect(ga, gb, U32(p.accent), 0, 0, 1);
    return changed;
}

// colourPick is a swatch of a colour the highway views draw in, with its
// name beside it; clicked, it opens a picker, and the colour picked there
// is kept in the settings under key, until "Default" takes it back.
void App::colourPick(const std::string& key, ImVec4 now, const char* name) {
    const Palette& p = PaletteOf(state_.theme);
    const float k = scale_, box = std::round(18 * k);
    ImGui::PushID(key.c_str());
    ImGui::BeginGroup();
    ImVec2 at = ImGui::GetCursorScreenPos();
    const float h = std::max(box, ImGui::GetFrameHeight());
    if (ImGui::InvisibleButton("##sw", ImVec2(box + 7 * k + ImGui::CalcTextSize(name).x, h))) ImGui::OpenPopup("pick");
    const bool hot = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 a(std::round(at.x), std::round(at.y + (h - box) / 2)), b(a.x + box, a.y + box);
    fx::VGradient(dl, a, b, fx::Blend(U32(now), IM_COL32(255, 255, 255, 255), 0.2f), U32(now));
    dl->AddRect(a, b, hot ? U32(p.text) : U32(p.staff), 3 * k, 0, 1);
    if (state_.colours.count(key)) dl->AddCircleFilled(ImVec2(b.x - 1, a.y + 1), 2.5f * k, U32(p.accent));  // picked, not the default
    ImVec2 ts = ImGui::CalcTextSize(name);
    dl->AddText(ImVec2(b.x + 7 * k, std::round(at.y + (h - ts.y) / 2)), hot ? U32(p.text) : fx::Blend(U32(p.text), U32(p.muted), 0.35f), name);
    ImGui::EndGroup();
    if (ImGui::BeginPopup("pick")) {
        float c[3] = {now.x, now.y, now.z};
        ImGui::SetNextItemWidth(190 * k);
        if (ImGui::ColorPicker3("##p", c, ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_DisplayHex))
            state_.colours[key] = HexOf(ImVec4(c[0], c[1], c[2], 1));
        ImGui::BeginDisabled(!state_.colours.count(key));
        if (ImGui::Button("Default")) state_.colours.erase(key);
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Done")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopID();
}

// colourGrid lays colourPicks out in rows: each item is its key, and its
// colour now with its name; then "Default colours" if any is picked.
void App::colourGrid(const std::vector<std::pair<std::string, std::pair<ImVec4, std::string>>>& items, int perRow) {
    const float k = scale_;
    float colW = 0;
    for (const auto& it : items) colW = std::max(colW, 18 * k + 7 * k + ImGui::CalcTextSize(it.second.second.c_str()).x + 14 * k);
    const float x0 = ImGui::GetCursorPosX();
    bool any = false;
    for (size_t i = 0; i < items.size(); i++) {
        if (i % size_t(perRow)) ImGui::SameLine(x0 + colW * float(i % size_t(perRow)));
        colourPick(items[i].first, items[i].second.first, items[i].second.second.c_str());
        any = any || state_.colours.count(items[i].first);
    }
    if (any && pill("Default colours##dc", false, "Back to the colours they came in"))
        for (const auto& it : items) state_.colours.erase(it.first);
}

std::string App::downloadText(const std::string& what) {
    const size_t sp = what.find(' ');
    return sp == std::string::npos ? " for " + what : " " + what.substr(sp + 1) + " for " + what.substr(0, sp);
}

bool App::check(const char* label, bool* v) {
    const Palette& p = PaletteOf(state_.theme);
    const float k = scale_, fade = ImGui::GetStyle().Alpha, box = std::round(18 * k);
    ImVec2 ts = ImGui::CalcTextSize(label, nullptr, true), at = ImGui::GetCursorScreenPos();
    const float h = std::max(box, ImGui::GetFrameHeight());
    bool clicked = ImGui::InvisibleButton(label, ImVec2(box + (ts.x > 0 ? 9 * k + ts.x : 0), h));
    if (clicked) *v = !*v;
    ImGuiID item = ImGui::GetItemID();
    const float lit = ease(item, ImGui::IsItemHovered() ? 1.0f : 0.0f, 20), on = ease(item + 1, *v ? 1.0f : 0.0f, 18);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 a(std::round(at.x), std::round(at.y + (h - box) / 2)), b(a.x + box, a.y + box);
    dl->AddRectFilled(a, b, fx::Blend(U32(p.frame, fade), U32(p.hover, fade), lit));
    if (on > 0) {
        // Ticked: filled with the accent, lit from above.
        fx::VGradient(dl, a, b, fx::Blend(U32(p.accent, on * fade), IM_COL32(255, 255, 255, int(255 * on * fade)), 0.18f), U32(p.accent, on * fade));
        drawIcon(dl, Icon::Tick, ImVec2(a.x + box / 2, a.y + box / 2), box * 0.36f * (0.6f + 0.4f * on), U32(p.accentText, on * fade));
    }
    dl->AddRect(a, b, fx::Blend(fx::Blend(U32(p.staff, fade), U32(p.muted, fade), lit), U32(p.accent, fade), on), 0, 0, 1);
    if (ts.x > 0) dl->AddText(ImVec2(b.x + 9 * k, std::round(at.y + (h - ts.y) / 2)), U32(p.text, fade), label, ImGui::FindRenderedTextEnd(label));
    return clicked;
}

// --- title bar ---

void App::drawMark(ImDrawList* dl, ImVec2 c, float size, float alpha) {
    const Palette& p = PaletteOf(state_.theme);
    // The outline on a 32-unit square, clockwise from the top bar's point
    // (tools/icon.py and the browser page's favicon draw the same one).
    static const float pts[6][2] = {{29.5f, 5.5f}, {15.1f, 11.0f}, {26.0f, 26.5f}, {2.5f, 26.5f}, {16.9f, 21.0f}, {6.0f, 5.5f}};
    const float u = size / 32;
    ImVec2 poly[6];
    for (int i = 0; i < 6; i++) poly[i] = ImVec2(c.x + (pts[i][0] - 16) * u, c.y + (pts[i][1] - 16) * u);
    // Lit from above: pale at the top, the accent deepening to the foot.
    const bool light = state_.theme == Theme::Light;
    ImU32 top = fx::Blend(U32(p.accent), IM_COL32_WHITE, light ? 0.12f : 0.62f), foot = fx::Blend(U32(p.accent), light ? IM_COL32_BLACK : IM_COL32(124, 77, 245, 255), light ? 0.2f : 0.55f);
    int from = dl->VtxBuffer.Size;
    dl->AddConcavePolyFilled(poly, 6, IM_COL32(255, 255, 255, int(255 * std::clamp(alpha, 0.0f, 1.0f))));
    fx::Shade(dl, from, c.y - 8 * u, c.y + 10 * u, top, foot);
}

void App::titleBar() {
    const Palette& p = PaletteOf(state_.theme);
    const float k = scale_, h = kTitleH * k;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 o = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    captionH_ = h;
    // The bars are lit from above: this one and the toolbar's first row
    // shade as one from the raised colour down to the window's.
    const float gap = ImGui::GetStyle().ItemSpacing.y, chromeH = (kTitleH + kToolbarH) * k + gap;
    fx::VGradient(dl, o, ImVec2(o.x + w, o.y + h + gap), U32(p.raised), fx::Blend(U32(p.raised), U32(p.bg), (h + gap) / chromeH));
    if (state_.theme == Theme::Dark) dl->AddLine(ImVec2(o.x, o.y + 0.5f), ImVec2(o.x + w, o.y + 0.5f), IM_COL32(255, 255, 255, 14), 1);
    // The mark, with a little light behind.
    ImVec2 m(std::round(o.x + 19 * k), std::round(o.y + h / 2));
    if (state_.theme != Theme::Light) fx::Glow(dl, m, 22 * k, 16 * k, U32(p.accent, 0.22f));
    drawMark(dl, m, 22 * k);
    ImGui::PushFont(bold_);
    std::string title = "Shredline";
    const float ty = std::round(o.y + (h - ImGui::GetFontSize()) / 2);
    dl->AddText(ImVec2(o.x + 36 * k, ty), U32(p.text), title.c_str());
    float x = o.x + 36 * k + ImGui::CalcTextSize(title.c_str()).x + 14 * k;
    ImGui::PopFont();
    if (loaded_) {
        // The artist quietly, then the song.
        std::string name = score_.title.empty() ? u8(fs::u8path(path_).stem()) : score_.title;
        if (!score_.artist.empty()) {
            std::string by = score_.artist + "  \xC2\xB7  ";
            dl->AddText(ImVec2(x, ty), U32(p.muted), by.c_str());
            x += ImGui::CalcTextSize(by.c_str()).x;
        }
        dl->AddText(ImVec2(x, ty), U32(p.text, 0.82f), name.c_str());
        x += ImGui::CalcTextSize(name.c_str()).x;
        // Unsaved changes: a dot in the accent colour.
        if (modified()) dl->AddCircleFilled(ImVec2(x + 10 * k, o.y + h / 2 + 1 * k), 3 * k, U32(p.accent), 12);
    }
    // Window buttons.
    if (!plat_->WindowButtons()) {
        captionButtonsX_ = w;
        ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + h));
        ImGui::Dummy(ImVec2(0, 0));
        return;
    }
    float bw = 46 * k;
    captionButtonsX_ = w - bw * 3;
    ImGui::SetCursorScreenPos(ImVec2(o.x + w - bw * 3, o.y));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0);
    auto winButton = [&](const char* id, Icon icon, bool danger) {
        ImVec2 at = ImGui::GetCursorScreenPos();
        bool clicked = ImGui::InvisibleButton(id, ImVec2(bw, h));
        bool hov = ImGui::IsItemHovered();
        float lit = ease(ImGui::GetItemID(), hov ? 1.0f : 0.0f, 20);
        if (lit > 0) dl->AddRectFilled(at, ImVec2(at.x + bw, at.y + h), danger ? IM_COL32(196, 43, 28, int(255 * lit)) : U32(p.hover, lit));
        drawIcon(dl, icon, ImVec2(std::round(at.x + bw / 2), std::round(at.y + h / 2)), 10 * k,
                 danger ? fx::Blend(U32(p.text, 0.8f), IM_COL32_WHITE, lit) : U32(p.text, 0.8f + 0.2f * lit));
        ImGui::SameLine(0, 0);
        return clicked;
    };
    if (winButton("##min", Icon::Minimise, false)) plat_->Minimise();
    if (winButton("##max", plat_->Maximised() ? Icon::Restore : Icon::Maximise, false)) plat_->ToggleMaximise();
    if (winButton("##close", Icon::Close, true)) RequestClose();
    ImGui::PopStyleVar();
    ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + h));
    ImGui::Dummy(ImVec2(0, 0));
}

// --- toolbar ---

void App::separator() {
    ImGui::SameLine(0, 7 * scale_);
    ImVec2 p = ImGui::GetCursorScreenPos();
    // A hairline that fades out at both ends.
    ImU32 c = U32(PaletteOf(state_.theme).border), none = c & ~IM_COL32_A_MASK;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float x = std::round(p.x), y0 = p.y + 4 * scale_, y1 = p.y + 28 * scale_, ym = (y0 + y1) / 2;
    fx::VGradient(dl, ImVec2(x, y0), ImVec2(x + 1, ym), none, c);
    fx::VGradient(dl, ImVec2(x, ym), ImVec2(x + 1, y1), c, none);
    ImGui::Dummy(ImVec2(1, 1));
    ImGui::SameLine(0, 7 * scale_);
}

void App::tooltip(const char* text) {
    if (text && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(9 * scale_, 6 * scale_));
        // Never dimmed, even on a button that's switched off.
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 1.0f);
        if (ImGui::BeginTooltip()) {
            popupBegun();
            ImGui::TextUnformatted(text);
            ImGui::EndTooltip();
        }
        ImGui::PopStyleVar(2);
    }
}

bool App::iconButton(const char* id, Icon icon, bool active, const char* tip, bool enabled) {
    const Palette& p = PaletteOf(state_.theme);
    const float k = scale_, s = 32 * k, fade = ImGui::GetStyle().Alpha;
    ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::BeginDisabled(!enabled);
    bool clicked = ImGui::InvisibleButton(id, ImVec2(s, s));
    bool hov = ImGui::IsItemHovered() && enabled, held = ImGui::IsItemActive() && enabled;
    ImGuiID item = ImGui::GetItemID();
    ImGui::EndDisabled();
    // Hover and being switched on both come up over a moment.
    const float lit = ease(item, hov ? 1.0f : 0.0f, 20), on = ease(item + 1, active ? 1.0f : 0.0f, 14);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 b(at.x + s, at.y + s);
    if (lit > 0) dl->AddRectFilled(at, b, U32(p.hover, lit * (held ? 1.0f : 0.8f) * (1 - 0.6f * on) * fade));
    if (on > 0) {
        // On: a wash of the accent, deeper towards a line of it underneath.
        fx::VGradient(dl, at, b, U32(p.accent, 0.05f * on * fade), U32(p.accent, (0.2f + 0.06f * lit) * on * fade));
        float inset = (1 - on) * s * 0.3f + 5 * k;
        dl->AddRectFilled(ImVec2(at.x + inset, b.y - std::max(1.0f, std::round(2 * k))), ImVec2(b.x - inset, b.y), U32(p.accent, on * fade));
    }
    ImU32 col = !enabled ? U32(p.muted, 0.5f * fade) : fx::Blend(U32(p.text, (0.68f + 0.32f * lit) * fade), U32(p.accent, fade), on);
    ImVec2 c(std::round(at.x + s / 2), std::round(at.y + s / 2) + (held ? std::round(1 * k) : 0));
    drawIcon(dl, icon, c, 8 * k, col);
    tooltip(tip);
    return clicked && enabled;
}

bool App::pill(const char* label, bool active, const char* tip) {
    const Palette& p = PaletteOf(state_.theme);
    // Flat and quiet, as kitchensink's: no fill until hovered, muted text,
    // and a faint accent wash with accent text when on.
    const float k = scale_, fade = ImGui::GetStyle().Alpha;
    ImVec2 ts = ImGui::CalcTextSize(label, nullptr, true);
    ImVec2 size(ts.x + 20 * k, ts.y + 14 * k), at = ImGui::GetCursorScreenPos();
    bool clicked = ImGui::InvisibleButton(label, size);
    bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    ImGuiID item = ImGui::GetItemID();
    const float lit = ease(item, hov ? 1.0f : 0.0f, 20), on = ease(item + 1, active ? 1.0f : 0.0f, 14);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 b(at.x + size.x, at.y + size.y);
    if (lit > 0) dl->AddRectFilled(at, b, U32(p.hover, lit * (held ? 1.0f : 0.8f) * (1 - 0.7f * on) * fade));
    if (on > 0) fx::VGradient(dl, at, b, U32(p.accent, (0.1f + 0.04f * lit) * on * fade), U32(p.accent, (0.2f + 0.06f * lit) * on * fade));
    ImU32 col = fx::Blend(fx::Blend(U32(p.muted, fade), U32(p.text, fade), lit * 0.8f), U32(p.accent, fade), on);
    dl->AddText(ImVec2(std::round(at.x + 10 * k), std::round(at.y + 7 * k) + (held ? std::round(1 * k) : 0)), col, label, ImGui::FindRenderedTextEnd(label));
    tooltip(tip);
    return clicked;
}

void App::drawIcon(ImDrawList* dl, Icon icon, ImVec2 c, float s, ImU32 col) {
    // Upright and level strokes are whole pixels wide on whole pixels, so
    // they're crisp; slanted and curved ones are smoothed.
    const float t = std::max(1.3f, 1.5f * scale_), tw = std::max(1.0f, std::round(1.5f * scale_));
    auto L = [&](float x0, float y0, float x1, float y1) { dl->AddLine(ImVec2(c.x + x0 * s, c.y + y0 * s), ImVec2(c.x + x1 * s, c.y + y1 * s), col, t); };
    auto H = [&](float x0, float x1, float y, float th) {
        float yy = std::round(c.y + y * s - th / 2);
        dl->AddRectFilled(ImVec2(std::round(c.x + x0 * s), yy), ImVec2(std::round(c.x + x1 * s), yy + th), col);
    };
    auto V = [&](float x, float y0, float y1, float th) {
        float xx = std::round(c.x + x * s - th / 2);
        dl->AddRectFilled(ImVec2(xx, std::round(c.y + y0 * s)), ImVec2(xx + th, std::round(c.y + y1 * s)), col);
    };
    auto box = [&](float x0, float y0, float x1, float y1, float rounding, float th) {
        ImVec2 a(std::round(c.x + x0 * s), std::round(c.y + y0 * s)), b(std::round(c.x + x1 * s), std::round(c.y + y1 * s));
        float off = int(th) % 2 == 0 ? 0.5f : 0.0f;  // AddRect draws half a pixel in, right for odd widths
        dl->AddRect(ImVec2(a.x + off, a.y + off), ImVec2(b.x - off, b.y - off), col, rounding, 0, th);
    };
    auto fill = [&](float x0, float y0, float x1, float y1, float rounding = 0) {
        dl->AddRectFilled(ImVec2(std::round(c.x + x0 * s), std::round(c.y + y0 * s)), ImVec2(std::round(c.x + x1 * s), std::round(c.y + y1 * s)), col, rounding);
    };
    auto P = [&](float x, float y) { return ImVec2(c.x + x * s, c.y + y * s); };
    // An arrowhead with its point at tip, facing along (dx, dy).
    auto head = [&](ImVec2 tip, float dx, float dy, float size) {
        float len = std::sqrt(dx * dx + dy * dy);
        dx /= len, dy /= len;
        ImVec2 back(tip.x - dx * size * s, tip.y - dy * size * s);
        dl->AddTriangleFilled(tip, ImVec2(back.x - dy * size * 0.62f * s, back.y + dx * size * 0.62f * s),
                              ImVec2(back.x + dy * size * 0.62f * s, back.y - dx * size * 0.62f * s), col);
    };
    switch (icon) {
    case Icon::Open: {
        // A folder: its tab, then its front.
        ImVec2 tab[4] = {P(-0.95f, -0.4f), P(-0.95f, -0.85f), P(-0.25f, -0.85f), P(0.05f, -0.5f)};
        dl->AddPolyline(tab, 4, col, 0, t);
        box(-1, -0.5f, 1, 0.85f, 2 * scale_, tw);
        break;
    }
    case Icon::Download: {
        // An arrow down into a tray.
        dl->AddLine(P(0, -0.95f), P(0, 0.35f), col, t);
        ImVec2 head[3] = {P(-0.5f, -0.15f), P(0, 0.38f), P(0.5f, -0.15f)};
        dl->AddPolyline(head, 3, col, 0, t);
        ImVec2 tray[4] = {P(-0.9f, 0.3f), P(-0.9f, 0.9f), P(0.9f, 0.9f), P(0.9f, 0.3f)};
        dl->AddPolyline(tray, 4, col, 0, t);
        break;
    }
    case Icon::Save:
        box(-0.9f, -0.9f, 0.9f, 0.9f, 2 * scale_, tw);
        box(-0.45f, -0.9f, 0.4f, -0.3f, 0, tw);
        box(-0.5f, 0.15f, 0.5f, 0.9f, 0, tw);
        break;
    case Icon::Play: dl->AddTriangleFilled(P(-0.6f, -0.9f), P(0.9f, 0), P(-0.6f, 0.9f), col); break;
    case Icon::Pause:
        fill(-0.75f, -0.85f, -0.2f, 0.85f, 1.5f * scale_);
        fill(0.2f, -0.85f, 0.75f, 0.85f, 1.5f * scale_);
        break;
    case Icon::Stop: fill(-0.75f, -0.75f, 0.75f, 0.75f, 2 * scale_); break;
    case Icon::Start:
        fill(-0.9f, -0.8f, -0.55f, 0.8f);
        dl->AddTriangleFilled(P(0.8f, -0.8f), P(-0.5f, 0), P(0.8f, 0.8f), col);
        break;
    case Icon::Loop: {
        // Round and back to the start: most of a circle, with an arrowhead.
        const float r = 0.78f * s, a0 = 0.45f, a1 = 5.35f;
        dl->PathArcTo(c, r, a0, a1, 20);
        dl->PathStroke(col, 0, t);
        ImVec2 end(c.x + r * std::cos(a1), c.y + r * std::sin(a1));
        head(ImVec2(end.x - std::sin(a1) * 0.42f * s, end.y + std::cos(a1) * 0.42f * s), -std::sin(a1), std::cos(a1), 0.62f);
        break;
    }
    case Icon::Metronome: {
        ImVec2 body[4] = {P(-0.72f, 0.9f), P(-0.28f, -0.9f), P(0.28f, -0.9f), P(0.72f, 0.9f)};
        dl->AddPolyline(body, 4, col, ImDrawFlags_Closed, t);
        L(0, 0.5f, 0.62f, -0.72f);
        break;
    }
    case Icon::CountIn: {
        for (int i = 0; i < 4; i++) dl->AddCircleFilled(ImVec2(c.x - 0.78f * s + i * 0.52f * s, c.y), 0.17f * s + (i == 0 ? 0.09f * s : 0), col, 12);
        break;
    }
    case Icon::Mixer:
        for (int i = -1; i <= 1; i++) {
            V(i * 0.62f, -0.9f, 0.9f, tw > 1 ? tw - 1 : 1);
            float y = i == -1 ? 0.3f : i == 0 ? -0.4f : 0.1f;
            fill(i * 0.62f - 0.27f, y - 0.17f, i * 0.62f + 0.27f, y + 0.17f, 1);
        }
        break;
    case Icon::Tracks:
        for (int i = 0; i < 3; i++) box(-0.9f, -0.95f + i * 0.7f, 0.9f, -0.45f + i * 0.7f, 1 * scale_, std::max(1.0f, tw - 1));
        break;
    case Icon::Page:
        for (int i = 0; i < 3; i++) H(-0.9f, 0.9f, -0.7f + i * 0.7f, tw);
        break;
    case Icon::Line:
        H(-1, 0.7f, 0, tw);
        head(P(1.05f, 0), 1, 0, 0.5f);
        V(-1, -0.6f, 0.6f, tw);
        break;
    case Icon::Theme:
        dl->AddCircle(c, 0.85f * s, col, 24, t);
        dl->PathArcTo(c, 0.85f * s, -1.5708f, 1.5708f, 14);
        dl->PathFillConvex(col);
        break;
    case Icon::Edit: {
        // A pencil, point down and to the left.
        ImVec2 body[5] = {P(-0.92f, 0.92f), P(-0.78f, 0.3f), P(0.42f, -0.9f), P(0.9f, -0.42f), P(-0.3f, 0.78f)};
        dl->AddPolyline(body, 5, col, ImDrawFlags_Closed, t);
        dl->AddLine(P(0.12f, -0.6f), P(0.6f, -0.12f), col, t * 0.85f);
        break;
    }
    case Icon::Undo:
    case Icon::Redo: {
        // An arrow bent back over the top, its head at the lower end.
        const float d = icon == Icon::Undo ? 1.0f : -1.0f, r = 0.72f * s;
        ImVec2 o(c.x + d * 0.08f * s, c.y + 0.22f * s);
        if (icon == Icon::Undo) dl->PathArcTo(o, r, 3.14159f, 6.9f, 16);
        else dl->PathArcTo(o, r, -3.758f, 0.0f, 16);
        dl->PathStroke(col, 0, t);
        head(ImVec2(o.x - d * r, o.y + 0.5f * s), 0, 1, 0.62f);
        break;
    }
    case Icon::Help: {
        ImFont* f = scoreBold_ ? scoreBold_ : ImGui::GetFont();
        ImVec2 ts = f->CalcTextSizeA(18 * scale_, 1e9f, 0, "?");
        dl->AddText(f, 18 * scale_, ImVec2(std::round(c.x - ts.x / 2), std::round(c.y - ts.y / 2)), col, "?");
        break;
    }
    case Icon::Minimise: H(-0.6f, 0.6f, 0, 1); break;
    case Icon::Maximise: box(-0.55f, -0.55f, 0.55f, 0.55f, 0, 1); break;
    case Icon::Restore:
        box(-0.6f, -0.35f, 0.35f, 0.6f, 0, 1);
        H(-0.35f, 0.6f, -0.55f, 1);
        V(0.55f, -0.6f, 0.35f, 1);
        break;
    case Icon::Close:
        dl->AddLine(P(-0.55f, -0.55f), P(0.55f, 0.55f), col, 1.1f);
        dl->AddLine(P(-0.55f, 0.55f), P(0.55f, -0.55f), col, 1.1f);
        break;
    case Icon::Speed: {
        dl->PathArcTo(ImVec2(c.x, c.y + 0.3f * s), 0.9f * s, 3.14159f, 6.28318f, 16);
        dl->PathStroke(col, 0, t);
        L(0, 0.3f, 0.5f, -0.35f);
        break;
    }
    case Icon::Search:
        dl->AddCircle(P(-0.15f, -0.15f), 0.62f * s, col, 20, t);
        dl->AddLine(P(0.32f, 0.32f), P(0.92f, 0.92f), col, t * 1.15f);
        break;
    case Icon::Tick: {
        ImVec2 pts[3] = {P(-0.7f, 0.05f), P(-0.2f, 0.55f), P(0.75f, -0.5f)};
        dl->AddPolyline(pts, 3, col, 0, t * 1.2f);
        break;
    }
    case Icon::Warn:
        fill(-0.12f, -0.7f, 0.12f, 0.2f, 1);
        dl->AddCircleFilled(P(0, 0.62f), 0.16f * s, col, 10);
        break;
    }
}

void App::toolbar() {
    const Palette& p = PaletteOf(state_.theme);
    const float k = scale_, h = kToolbarH * k;
    ImVec2 o = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // The title bar's shading carries on down the first row.
    {
        const float above = kTitleH * k + ImGui::GetStyle().ItemSpacing.y;
        fx::VGradient(dl, o, ImVec2(o.x + w, o.y + h), fx::Blend(U32(p.raised), U32(p.bg), above / (above + h)), U32(p.bg));
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x + 10 * k, o.y + (h - 32 * k) / 2));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4 * k, 4 * k));
    // A narrow window wraps the toolbar's groups onto more rows: group
    // starts the next group (width, in unscaled pixels) after a separator,
    // or on a new row if it wouldn't fit.
    int rows = 1;
    const float limit = o.x + w - 10 * k - 76 * k;  // theme and help stay on the first row
    auto group = [&](float width) {
        ImGui::SameLine(0, 0);
        float x = ImGui::GetCursorScreenPos().x;
        if (x + 15 * k + width * k > (rows == 1 ? limit : o.x + w - 10 * k)) {
            ImGui::NewLine();
            ImGui::SetCursorScreenPos(ImVec2(o.x + 10 * k, o.y + h * float(rows) + (h - 32 * k) / 2));
            rows++;
        } else {
            separator();
        }
    };

    if (iconButton("##open", Icon::Open, false, "Open a tab (Ctrl+O)")) openRequested_ = true;
    ImGui::SameLine();
    if (iconButton("##save", Icon::Save, false, "Save as .gp (Ctrl+S)", loaded_ && modified())) save();
    // The shown track's tuning, beside the position.
    std::string tuneBar;
    if (loaded_ && !view_.tracks.empty()) {
        // On the highway, the part it shows; no tuning for keys, whose
        // strings are only make-believe.
        int shown = view_.highway && highwayTrack() >= 0 ? highwayTrack() : view_.tracks[0].track;
        const Track& t = score_.tracks[size_t(shown)];
        if (!t.Percussion() && !t.Main().tuning.empty() && !IsKeyboard(t) && t.Main().showTab) {
            tuneBar = tuningText(t.Main());
            if (t.Main().capo > 0) tuneBar += "   Capo " + std::to_string(t.Main().capo);
        }
    }
    // Where we are, as a small display: the bar and the time, what's now
    // bright and the totals quiet, then the tuning. Each number has the
    // room its widest takes in this song (every digit an 8), so nothing
    // shifts as it plays.
    std::string barNow = "\xE2\x80\x94", barAll, timeNow, timeAll;
    if (loaded_ && !seq_.plays.empty()) {
        double pos = player_.Position();
        int play = std::clamp(seq_.PlayAt(pos), 0, int(seq_.plays.size()) - 1);
        barNow = std::to_string(seq_.plays[size_t(play)].bar + 1);
        barAll = " / " + std::to_string(score_.Bars());
        timeNow = clock(pos);
        timeAll = " / " + clock(seq_.length);
    }
    auto widest = [](std::string t) {
        for (char& c : t)
            if (c >= '0' && c <= '9') c = '8';
        return t;
    };
    ImGui::PushFont(bold_);
    const float barNowW = ImGui::CalcTextSize(barAll.empty() ? barNow.c_str() : widest(std::to_string(score_.Bars())).c_str()).x;
    const float timeNowW = timeAll.empty() ? 0 : ImGui::CalcTextSize(widest(clock(seq_.length)).c_str()).x;
    ImGui::PopFont();
    const float barLabelW = ImGui::CalcTextSize("Bar ").x, barAllW = ImGui::CalcTextSize(barAll.c_str()).x;
    const float timeAllW = ImGui::CalcTextSize(widest(timeAll).c_str()).x;
    const float tuneW = tuneBar.empty() ? 0 : ImGui::CalcTextSize(tuneBar.c_str()).x + 21 * k;
    const float readW = 10 * k + barLabelW + barNowW + barAllW + (timeAll.empty() ? 0 : 14 * k + timeNowW + timeAllW) + 10 * k + tuneW;
    group(3 * 32 + 2 * 4 + 8 + readW / k);
    if (iconButton("##start", Icon::Start, false, "To the start (Home)", loaded_)) {
        player_.Seek(selectionStart());
        wantScrollY_ = vs_.hasSelection ? -1.0f : 0.0f;
    }
    ImGui::SameLine();
    bool playing = player_.Playing();
    {
        // Playing: a little light behind the button.
        ImVec2 at = ImGui::GetCursorScreenPos();
        float glow = ease(ImGui::GetID("##playglow"), playing ? 1.0f : 0.0f, 8);
        if (glow > 0 && state_.theme != Theme::Light) fx::Glow(dl, ImVec2(at.x + 16 * k, at.y + 16 * k), 34 * k, 26 * k, U32(p.accent, 0.2f * glow));
    }
    if (iconButton("##play", playing ? Icon::Pause : Icon::Play, playing, playing ? "Pause (Space)" : "Play (Space)", loaded_)) togglePlay();
    ImGui::SameLine();
    if (iconButton("##stop", Icon::Stop, false, "Stop", loaded_)) stop();
    ImGui::SameLine(0, 8 * k);
    {
        ImVec2 at = ImGui::GetCursorScreenPos();
        const float top = std::round(at.y + 2 * k), bottom = std::round(at.y + 30 * k);
        ImVec2 a(std::round(at.x), top), b(std::round(at.x + readW), bottom);
        // Sunk into the bar: darker than it, shaded at its top edge.
        ImU32 well = fx::Blend(U32(p.bg), IM_COL32(0, 0, 0, 255), state_.theme == Theme::Light ? 0.045f : 0.32f);
        if (state_.theme == Theme::Oled) well = U32(p.card);
        dl->AddRectFilled(a, b, well);
        fx::VGradient(dl, ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, a.y + 5 * k), IM_COL32(0, 0, 0, state_.theme == Theme::Light ? 14 : 60), IM_COL32(0, 0, 0, 0));
        dl->AddRect(a, b, U32(p.border, state_.theme == Theme::Light ? 0.9f : 0.75f), 0, 0, 1);
        const float ty = std::round(at.y + (32 * k - ImGui::GetFontSize()) / 2);
        float x = a.x + 10 * k;
        dl->AddText(ImVec2(x, ty), U32(p.muted), "Bar ");
        x += barLabelW;
        ImGui::PushFont(bold_);
        // The numbers that change are set to the right of their room.
        dl->AddText(ImVec2(std::round(x + barNowW - ImGui::CalcTextSize(barNow.c_str()).x), ty), U32(loaded_ ? p.text : p.muted), barNow.c_str());
        ImGui::PopFont();
        x += barNowW;
        dl->AddText(ImVec2(x, ty), U32(p.muted), barAll.c_str());
        x += barAllW;
        if (!timeAll.empty()) {
            x += 14 * k;
            ImGui::PushFont(bold_);
            dl->AddText(ImVec2(std::round(x + timeNowW - ImGui::CalcTextSize(timeNow.c_str()).x), ty), U32(p.text), timeNow.c_str());
            ImGui::PopFont();
            x += timeNowW;
            dl->AddText(ImVec2(x, ty), U32(p.muted), timeAll.c_str());
            x += timeAllW;
        }
        x += 10 * k;
        if (!tuneBar.empty()) {
            dl->AddLine(ImVec2(std::round(x) + 0.5f, a.y + 6 * k), ImVec2(std::round(x) + 0.5f, b.y - 6 * k), U32(p.border), 1);
            dl->AddText(ImVec2(x + 11 * k, ty), U32(p.text, 0.78f), tuneBar.c_str());
        }
        ImGui::Dummy(ImVec2(readW, 32 * k));
        if (!tuneBar.empty() && ImGui::IsMouseHoveringRect(ImVec2(x, at.y), ImVec2(a.x + readW, at.y + 32 * k))) {
            tooltip(("Tuning of " + score_.tracks[size_t(view_.tracks[0].track)].name + ", low string first").c_str());
        }
    }
    group(230);
    if (iconButton("##loop", Icon::Loop, loop_, vs_.hasSelection ? "Loop the selection (Ctrl+L)" : "Loop the song (Ctrl+L)", loaded_)) {
        loop_ = !loop_;
        applyRange();
    }
    ImGui::SameLine();
    if (iconButton("##metro", Icon::Metronome, state_.metronome, "Metronome (M)")) {
        state_.metronome = !state_.metronome;
        player_.SetClick(state_.metronome);
    }
    ImGui::SameLine();
    if (iconButton("##count", Icon::CountIn, state_.countIn, "Count in a bar first (C)")) {
        state_.countIn = !state_.countIn;
        player_.SetCountIn(state_.countIn);
    }
    ImGui::SameLine(0, 6 * k);
    {
        char buf[48];
        std::snprintf(buf, sizeof buf, "%d%%%s##speed", int(std::lround(speed_ * 100)), rampOn_ ? " \xE2\x86\x97" : "");
        if (pill(buf, std::fabs(speed_ - 1) > 0.001 || rampOn_, "Speed")) ImGui::OpenPopup("speed");
        speedPopup();
    }
    ImGui::SameLine(0, 4 * k);
    {
        char buf[48];
        std::snprintf(buf, sizeof buf, "%+d st##tr", transpose_);
        if (transpose_ == 0) std::snprintf(buf, sizeof buf, "Pitch##tr");
        if (pill(buf, transpose_ != 0, "Transpose playback (semitones)")) ImGui::OpenPopup("transpose");
        popupFade("transpose");
        if (!ImGui::BeginPopup("transpose")) {
            popupClosed("transpose");
        } else {
            popupBegun("transpose");
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6 * k, 6 * k));
            ImGui::TextDisabled("Transpose playback");
            {
                // A semitone at a time either side of the slider.
                auto stepTo = [&](int to) {
                    transpose_ = std::clamp(to, -12, 12);
                    player_.SetTranspose(transpose_);
                };
                if (stepButton("##trdown", false, transpose_ > -12, "A semitone down")) stepTo(transpose_ - 1);
                ImGui::SameLine();
                float f = float(transpose_);
                if (slider("##trs", &f, -12, 12, 180 * k, U32(p.accent), 0)) stepTo(int(std::lround(f)));
                ImGui::SameLine();
                if (stepButton("##trup", true, transpose_ < 12, "A semitone up")) stepTo(transpose_ + 1);
                ImGui::SameLine(0, 10 * k);
                ImGui::AlignTextToFramePadding();
                ImGui::Text(transpose_ == 0 ? "no change" : std::abs(transpose_) == 1 ? "%+d semitone" : "%+d semitones", transpose_);
                ImGui::Dummy(ImVec2(202 * k + 2 * ImGui::GetFrameHeight() + ImGui::CalcTextSize("+12 semitones").x, 0));
            }
            if (ImGui::Button("Reset")) {
                transpose_ = 0;
                player_.SetTranspose(0);
            }
            ImGui::PopStyleVar();
            ImGui::EndPopup();
            ImGui::PopStyleVar();
        }
    }
    {
        // The track shown, by name: click for the list.
        std::string label = "Tracks";
        if (loaded_ && view_.tracks.size() == 1) {
            const Track& tr = score_.tracks[size_t(view_.tracks[0].track)];
            label = tr.name.empty() ? "Track " + std::to_string(view_.tracks[0].track + 1) : tr.name;
            if (label.size() > 22) label = label.substr(0, 20) + "\xE2\x80\xA6";
        } else if (loaded_) {
            label = std::to_string(view_.tracks.size()) + " tracks";
        }
        label += "##trk";
        // The highway picks its track on itself, top left.
        bool trackMenu = !(loaded_ && view_.highway);
        float w = trackMenu ? ImGui::CalcTextSize(label.c_str(), nullptr, true).x + 28 * k : 0;
        float views = 6;
        for (const char* nm : {"Tab", "Both", "Notation", "Highway"}) views += ImGui::CalcTextSize(nm).x / k + 20;
        group(w / k + views);
        if (trackMenu) {
            if (pill(label.c_str(), false, "Tracks shown (Tab / Shift+Tab: next / previous, F3: all)") && loaded_) ImGui::OpenPopup("tracks");
            tracksPopup();
            // Tab, both, or standard notation, for the stringed tracks shown.
            ImGui::SameLine(0, 5 * k);
        }
        int mode = -1;
        if (loaded_)
            for (const auto& v : view_.tracks) {
                const Track& tr = score_.tracks[size_t(v.track)];
                if (tr.Percussion() || tr.Main().tuning.empty()) continue;
                int m = v.standard && v.tab ? 1 : v.tab ? 0 : 2;
                mode = mode == -1 || mode == m ? m : 3;
            }
        const char* names[4] = {"Tab##vm", "Both##vm", "Notation##vm", "Highway##vm"};
        const char* tips[3] = {"Tab only", "Notation above tab", "Standard notation only"};
        // The four views are one control: a faint frame holds them together.
        {
            ImVec2 at = ImGui::GetCursorScreenPos();
            float cw = 0;
            for (const char* nm : names) cw += ImGui::CalcTextSize(nm, nullptr, true).x + 20 * k;
            ImVec2 a(std::round(at.x - 1), std::round(at.y - 1)), b(std::round(at.x + cw + 1), std::round(at.y + ImGui::GetFontSize() + 14 * k + 1));
            dl->AddRectFilled(a, b, U32(p.frame, state_.theme == Theme::Light ? 0.7f : 0.45f));
            dl->AddRect(a, b, U32(p.border, 0.7f), 0, 0, 1);
        }
        ImGui::BeginDisabled(mode == -1);
        for (int m = 0; m < 3; m++) {
            if (m) ImGui::SameLine(0, 0);
            if (pill(names[m], mode == m && !view_.highway, tips[m])) {
                setHighway(false);
                setNotation(m);
            }
        }
        ImGui::EndDisabled();
        ImGui::SameLine(0, 0);
        if (pill(names[3], view_.highway, "Highway: notes coming towards you (H; Shift+H for its style)") && loaded_) setHighway(!view_.highway);
    }
    group(80);
    if (iconButton("##view", view_.horizontal ? Icon::Line : Icon::Page, false,
                   view_.horizontal ? "One long line (V for pages)" : "Pages (V for one long line)", loaded_)) {
        view_.horizontal = !view_.horizontal;
        layoutDirty_ = true;
    }
    ImGui::SameLine();
    if (iconButton("##mixer", Icon::Mixer, state_.mixerOpen, "Mixer", loaded_)) state_.mixerOpen = !state_.mixerOpen;
    group(110);
    if (iconButton("##edit", Icon::Edit, editMode_, "Edit (E): fix frets, strings and rhythm", loaded_)) {
        editMode_ = !editMode_;
        if (editMode_) {
            ClampCaret(score_, caret_);
            setHighway(false);
        }
    }
    ImGui::SameLine();
    if (iconButton("##undo", Icon::Undo, false, "Undo (Ctrl+Z)", hist_.CanUndo())) {
        if (hist_.Undo(score_, caret_)) afterEdit();
    }
    ImGui::SameLine();
    if (iconButton("##redo", Icon::Redo, false, "Redo (Ctrl+Y)", hist_.CanRedo())) {
        if (hist_.Redo(score_, caret_)) afterEdit();
    }
    // Right-hand side of the first row: theme and help, and in the
    // browser the desktop app to download.
    float right = o.x + w - 10 * k - 32 * k * 2 - 4 * k;
    if (const std::string dlFor = plat_->Download(); !dlFor.empty() && loaded_) {
        ImGui::SameLine();
        ImGui::SetCursorScreenPos(ImVec2(right - 36 * k - 6 * k, o.y + (h - 32 * k) / 2));
        const std::string tip = "Download Shredline" + downloadText(dlFor);
        if (iconButton("##download", Icon::Download, false, tip.c_str())) plat_->StartDownload();
    }
    ImGui::SameLine();
    ImGui::SetCursorScreenPos(ImVec2(right, o.y + (h - 32 * k) / 2));
    const char* themeTip = state_.theme == Theme::Dark ? "Theme: dark (Ctrl+T)" : state_.theme == Theme::Oled ? "Theme: OLED black (Ctrl+T)" : "Theme: light (Ctrl+T)";
    if (iconButton("##theme", Icon::Theme, false, themeTip)) state_.theme = NextTheme(state_.theme);
    ImGui::SetCursorScreenPos(ImVec2(right + 36 * k, o.y + (h - 32 * k) / 2));
    if (iconButton("##help", Icon::Help, false, "Keyboard shortcuts (F1)")) helpRequested_ = true;
    ImGui::PopStyleVar();
    float total = h * float(rows);
    dl->AddLine(ImVec2(o.x, o.y + total - 1), ImVec2(o.x + w, o.y + total - 1), U32(p.border), 1);
    ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + total));
    ImGui::Dummy(ImVec2(0, 0));
}

void App::speedPopup() {
    popupFade("speed");
    if (!ImGui::BeginPopup("speed")) {
        popupClosed("speed");
        return;
    }
    popupBegun("speed");
    const float k = scale_;
    const Palette& p = PaletteOf(state_.theme);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6 * k, 7 * k));
    // A slider with what it's set to beside it.
    const float sw = 190 * k;
    auto row = [&](const char* id, int& v, int lo, int hi, const char* fmt) {
        float f = float(v);
        bool changed = slider(id, &f, float(lo), float(hi), sw, U32(p.accent));
        if (changed) v = int(std::lround(f));
        ImGui::SameLine(0, 10 * k);
        ImGui::AlignTextToFramePadding();
        char buf[48];
        std::snprintf(buf, sizeof buf, fmt, v);
        ImGui::TextUnformatted(buf);
        return changed;
    };
    ImGui::TextDisabled("Speed");
    int pct = int(std::lround(speed_ * 100));
    if (row("##sp", pct, 25, 150, "%d%%")) {
        speed_ = pct / 100.0;
        player_.SetSpeed(speed_);
    }
    for (int v : {50, 75, 90, 100}) {
        char b[16];
        std::snprintf(b, sizeof b, "%d%%", v);
        if (pill(b, pct == v)) {
            speed_ = v / 100.0;
            player_.SetSpeed(speed_);
        }
        ImGui::SameLine();
    }
    ImGui::NewLine();
    ImGui::Separator();
    check("Speed up each time round the loop", &rampOn_);
    ImGui::BeginDisabled(!rampOn_);
    int a = int(std::lround(rampStart_ * 100)), st = int(std::lround(rampStep_ * 100)), t = int(std::lround(rampTarget_ * 100));
    if (row("##rs", a, 25, 150, "from %d%%")) rampStart_ = a / 100.0;
    if (row("##rst", st, 1, 20, "by %d%% a loop")) rampStep_ = st / 100.0;
    if (row("##rt", t, 25, 150, "up to %d%%")) rampTarget_ = t / 100.0;
    ImGui::EndDisabled();
    // Room for the widest line, so the popup doesn't change width.
    ImGui::Dummy(ImVec2(sw + 10 * k + ImGui::CalcTextSize("by 20% a loop").x, 0));
    if (rampOn_ && !loop_) ImGui::TextDisabled("Turn the loop on to use this.");
    ImGui::PopStyleVar();
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}

ViewTrack App::defaultView(int t) const {
    const Track& tr = score_.tracks[size_t(t)];
    ViewTrack v;
    v.track = t;
    v.standard = tr.Percussion() || tr.Main().tuning.empty() || tr.Main().showStandard;
    v.tab = !tr.Percussion() && !tr.Main().tuning.empty() && tr.Main().showTab;
    if (!v.standard && !v.tab) v.tab = true;
    // Keep the notation chosen for the tracks shown now.
    for (const auto& o : view_.tracks) {
        const Track& ot = score_.tracks[size_t(o.track)];
        if (ot.Percussion() || ot.Main().tuning.empty() || tr.Percussion() || tr.Main().tuning.empty()) continue;
        v.standard = o.standard;
        v.tab = o.tab;
        break;
    }
    return v;
}

void App::showOnly(int t) {
    if (t < 0 || t >= int(score_.tracks.size())) return;
    ViewTrack v = defaultView(t);
    for (const auto& o : view_.tracks)
        if (o.track == t) v = o;
    if (view_.tracks.size() > 1) multiBefore_ = view_.tracks;
    view_.tracks = {v};
    caret_.track = t;
    caret_.staff = 0;
    ClampCaret(score_, caret_);
    layoutDirty_ = true;
    const Track& tr = score_.tracks[size_t(t)];
    message(tr.name.empty() ? "Track " + std::to_string(t + 1) : tr.name);
}

void App::toggleMultitrack() {
    if (view_.tracks.size() > 1) {
        showOnly(caret_.track);
        return;
    }
    std::vector<ViewTrack> all = multiBefore_;
    if (all.size() < 2) {
        all.clear();
        for (int t = 0; t < int(score_.tracks.size()); t++) all.push_back(defaultView(t));
    }
    view_.tracks = all;
    layoutDirty_ = true;
}

void App::setNotation(int mode) {
    for (auto& v : view_.tracks) {
        const Track& tr = score_.tracks[size_t(v.track)];
        if (tr.Percussion() || tr.Main().tuning.empty()) continue;
        v.tab = mode != 2;
        v.standard = mode != 0;
    }
    layoutDirty_ = true;
}

void App::tracksPopup() {
    popupFade("tracks");
    if (!ImGui::BeginPopup("tracks")) {
        popupClosed("tracks");
        return;
    }
    popupBegun("tracks");
    const Palette& p = PaletteOf(state_.theme);
    const float k = scale_;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6 * k, 6 * k));
    ImGui::TextDisabled("Tracks shown, top to bottom. Pick several for a multitrack view.");
    bool changed = false;
    if (ImGui::BeginTable("tr", 4, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_PadOuterX)) {
        for (size_t t = 0; t < score_.tracks.size(); t++) {
            const Track& tr = score_.tracks[t];
            ImGui::PushID(int(t));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            auto it = std::find_if(view_.tracks.begin(), view_.tracks.end(), [&](const ViewTrack& v) { return v.track == int(t); });
            bool shown = it != view_.tracks.end();
            if (check("##show", &shown)) {
                if (shown) {
                    ViewTrack v;
                    v.track = int(t);
                    v.standard = tr.Percussion() || tr.Main().tuning.empty() || tr.Main().showStandard;
                    v.tab = !tr.Percussion() && !tr.Main().tuning.empty() && tr.Main().showTab;
                    if (!v.standard && !v.tab) v.tab = true;
                    // Keep the file's order.
                    auto at = std::find_if(view_.tracks.begin(), view_.tracks.end(), [&](const ViewTrack& x) { return x.track > int(t); });
                    view_.tracks.insert(at, v);
                } else if (view_.tracks.size() > 1) {
                    view_.tracks.erase(it);
                }
                changed = true;
            }
            ImGui::TableNextColumn();
            ImVec2 c = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(c.x + 5 * k, c.y + ImGui::GetFrameHeight() / 2), 4.5f * k, U32(trackColour(tr)));
            ImGui::Dummy(ImVec2(12 * k, ImGui::GetFrameHeight()));
            ImGui::SameLine();
            std::string name = tr.name.empty() ? "Track " + std::to_string(t + 1) : tr.name;
            if (ImGui::Selectable(name.c_str(), false, ImGuiSelectableFlags_None, ImVec2(220 * k, ImGui::GetFrameHeight()))) {
                // Just this one.
                ViewTrack v;
                v.track = int(t);
                auto old = std::find_if(view_.tracks.begin(), view_.tracks.end(), [&](const ViewTrack& x) { return x.track == int(t); });
                if (old != view_.tracks.end()) v = *old;
                else {
                    v.standard = tr.Percussion() || tr.Main().tuning.empty() || tr.Main().showStandard;
                    v.tab = !tr.Percussion() && !tr.Main().tuning.empty() && tr.Main().showTab;
                    if (!v.standard && !v.tab) v.tab = true;
                }
                view_.tracks = {v};
                caret_.track = int(t);
                caret_.staff = 0;
                changed = true;
            }
            tooltip("Show only this track");
            ImGui::TableNextColumn();
            ImGui::TextColored(p.muted, "%s", tr.Percussion() ? "Drums" : instrumentName(tr.program));
            ImGui::TableNextColumn();
            if (shown && it != view_.tracks.end()) {
                bool stringed = !tr.Percussion() && !tr.Main().tuning.empty();
                ViewTrack& v = *it;
                ImGui::BeginDisabled(!stringed);
                if (pill("Notation", v.standard && stringed) && stringed) {
                    v.standard = !v.standard;
                    if (!v.standard && !v.tab) v.tab = true;
                    changed = true;
                }
                ImGui::SameLine();
                if (pill("Tab", v.tab && stringed) && stringed) {
                    v.tab = !v.tab;
                    if (!v.standard && !v.tab) v.standard = true;
                    changed = true;
                }
                ImGui::EndDisabled();
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (ImGui::Button("Show all")) {
        std::vector<ViewTrack> all;
        for (size_t t = 0; t < score_.tracks.size(); t++) {
            auto it = std::find_if(view_.tracks.begin(), view_.tracks.end(), [&](const ViewTrack& v) { return v.track == int(t); });
            if (it != view_.tracks.end()) all.push_back(*it);
            else {
                const Track& tr = score_.tracks[t];
                ViewTrack v;
                v.track = int(t);
                v.standard = tr.Percussion() || tr.Main().tuning.empty();
                v.tab = !v.standard;
                all.push_back(v);
            }
        }
        view_.tracks = all;
        changed = true;
    }
    ImGui::PopStyleVar();
    if (changed) {
        layoutDirty_ = true;
        bool caretShown = false;
        for (const auto& v : view_.tracks) caretShown |= v.track == caret_.track;
        if (!caretShown) {
            caret_.track = view_.tracks[0].track;
            caret_.staff = 0;
        }
    }
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}

// --- the score ---

void App::emptyState(ImVec2 size) {
    const Palette& p = PaletteOf(state_.theme);
    const float k = scale_;
    const bool light = state_.theme == Theme::Light;
    ImGui::BeginChild("empty", size, 0, ImGuiWindowFlags_NoScrollbar);
    ImVec2 o = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // It comes in over half a second the first time it's shown.
    if (emptySince_ < 0) emptySince_ = now_;
    const float in = fx::EaseOut(float((now_ - emptySince_) / 0.7));
    if (in < 1) moving_ = true;

    // Recent files that are still there.
    std::vector<const std::string*> recent;
    for (const auto& r : state_.recent) {
        if (recent.size() >= 6) break;
        if (fs::exists(fs::u8path(r))) recent.push_back(&r);
    }
    const float neckH = 100 * k, rowH = 30 * k;
    const float total = neckH + 44 * k + 50 * k + 34 * k + 40 * k + (recent.empty() ? 0 : 46 * k + rowH * float(recent.size()));
    const float cx = std::round(o.x + size.x / 2);
    float y = std::round(o.y + std::max(26 * k, (size.y - total) * 0.4f));

    // A stretch of neck across the top: six strings in the highway's
    // colours, fading out at both ends, frets, and a run of notes on it.
    {
        const float W = std::min(820 * k, size.x - 48 * k), half = W / 2 * (0.25f + 0.75f * in), gap = neckH / 5;
        const float mid = y + neckH / 2;
        // (Not on OLED, where the ground stays true black.)
        if (state_.theme != Theme::Oled) fx::Glow(dl, ImVec2(cx, mid), W * 0.5f, 150 * k, U32(p.accent, (light ? 0.07f : 0.13f) * in));
        const int frets = 12;
        const float fretW = W / frets;
        auto fretX = [&](float f) { return cx - W / 2 + f * fretW; };
        // How much shows at x: all of it in the middle, nothing at the ends.
        auto shows = [&](float x) { return std::clamp(1 - std::fabs(x - cx) / std::max(1.0f, half), 0.0f, 1.0f); };
        for (int f = 1; f < frets; f++) {
            float x = std::round(fretX(float(f))), a = std::pow(shows(x), 0.7f) * in;
            ImU32 c = U32(p.staff, (light ? 0.7f : 0.8f) * a), none = c & ~IM_COL32_A_MASK;
            fx::VGradient(dl, ImVec2(x, y - 12 * k), ImVec2(x + 1, mid), none, c);
            fx::VGradient(dl, ImVec2(x, mid), ImVec2(x + 1, y + neckH + 12 * k), c, none);
        }
        for (int f : {3, 5, 7, 9}) {
            float x = fretX(float(f) - 0.5f);
            dl->AddCircleFilled(ImVec2(x, mid), 4 * k, U32(p.muted, 0.28f * shows(x) * in), 16);
        }
        for (int s = 1; s <= 6; s++) {  // the highest string at the top, as tab has it
            float sy = std::round(y + gap * float(6 - s)), th = std::max(1.0f, std::round((1.0f + 0.3f * float(6 - s)) * k));
            ImU32 c = U32(LaneColour(s, 6, state_.theme), light ? 0.85f : 0.8f), none = c & ~IM_COL32_A_MASK;
            fx::HGradient(dl, ImVec2(cx - half, sy - th / 2), ImVec2(cx, sy + th / 2), none, c);
            fx::HGradient(dl, ImVec2(cx, sy - th / 2), ImVec2(cx + half, sy + th / 2), c, none);
        }
        // The notes: a run climbing the neck, each lit as on the highway.
        struct Dot {
            int string, fret;
        };
        static const Dot run[] = {{1, 3}, {2, 2}, {2, 5}, {3, 4}, {3, 7}, {4, 6}, {5, 5}, {5, 8}, {6, 7}, {6, 10}};
        ImFont* nf = scoreBold_ ? scoreBold_ : ImGui::GetFont();
        int i = 0;
        for (const Dot& d : run) {
            // One after another as the screen comes in.
            float t = std::clamp(in * 2.2f - float(i++) * 0.12f, 0.0f, 1.0f);
            if (t <= 0) continue;
            ImVec2 c(std::round(fretX(float(d.fret) - 0.5f)), std::round(y + gap * float(6 - d.string)));
            ImVec4 col = LaneColour(d.string, 6, state_.theme);
            const float hw = 13 * k * (0.7f + 0.3f * t), hh = 10 * k * (0.7f + 0.3f * t);
            ImVec2 a(c.x - hw, c.y - hh), b(c.x + hw, c.y + hh);
            if (!light) fx::Halo(dl, a, b, 9 * k, U32(col, 0.3f * t));
            fx::VGradient(dl, a, b, U32(mix4(col, ImVec4(1, 1, 1, 1), 0.28f), t), U32(mix4(col, ImVec4(0, 0, 0, 1), 0.1f), t));
            char num[8];
            std::snprintf(num, sizeof num, "%d", d.fret);
            ImVec2 ts = nf->CalcTextSizeA(15 * k, 1e9f, 0, num);
            dl->AddText(nf, 15 * k, ImVec2(std::round(c.x - ts.x / 2), std::round(c.y - ts.y / 2)), IM_COL32(17, 17, 20, int(255 * t)), num);
        }
        y += neckH + 44 * k;
    }

    // The mark and the name, large, with a little of the accent in the
    // name's lower half.
    {
        ImFont* tf = highwayFont_ ? highwayFont_ : title_;
        const float fsz = 40 * k, markW = 46 * k, gap = 12 * k;
        ImVec2 ts = tf->CalcTextSizeA(fsz, 1e9f, 0, "Shredline");
        ImVec2 at(std::round(cx - (markW + gap + ts.x) / 2 + markW + gap), std::round(y - 6 * k + (1 - in) * 8 * k));
        ImVec2 mc(std::round(at.x - gap - markW / 2), std::round(at.y + fsz * 0.56f));
        if (!light) fx::Glow(dl, mc, 46 * k, 36 * k, U32(p.accent, (state_.theme == Theme::Oled ? 0.2f : 0.26f) * in));
        drawMark(dl, mc, markW, in);
        int from = dl->VtxBuffer.Size;
        dl->AddText(tf, fsz, at, U32(p.text, in), "Shredline");
        fx::Shade(dl, from, at.y + fsz * 0.25f, at.y + fsz, U32(p.text), fx::Blend(U32(p.text), U32(p.accent), light ? 0.75f : 0.6f));
        y += 50 * k;
    }
    // What to do: the key as a cap, then the rest.
    {
        const char* before = "Open a tab to start:";
        const char* after = "searches your music, or drop a tab, MIDI or Rocksmith file here.";
        const float capW = keycaps(dl, ImVec2(0, 0), "Ctrl+O", true);
        const float w = ImGui::CalcTextSize(before).x + 8 * k + capW + 8 * k + ImGui::CalcTextSize(after).x;
        float x = std::round(cx - w / 2);
        dl->AddText(ImVec2(x, y), U32(p.muted, in), before);
        x += ImGui::CalcTextSize(before).x + 8 * k;
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, in);
        x += keycaps(dl, ImVec2(x, y - 3 * k), "Ctrl+O") + 8 * k;
        ImGui::PopStyleVar();
        dl->AddText(ImVec2(x, y), U32(p.muted, in), after);
        y += 34 * k;
    }
    // The one bright button in the app.
    {
        ImVec2 bs(150 * k, 38 * k), a(std::round(cx - bs.x / 2), std::round(y)), b(a.x + bs.x, a.y + bs.y);
        ImGui::SetCursorScreenPos(a);
        if (ImGui::InvisibleButton("##openbig", bs)) openRequested_ = true;
        const bool held = ImGui::IsItemActive();
        const float lit = ease(ImGui::GetItemID(), ImGui::IsItemHovered() ? 1.0f : 0.0f, 16);
        fx::Halo(dl, a, b, (10 + 8 * lit) * k, U32(p.accent, (light ? 0.18f : 0.26f) * (0.6f + 0.4f * lit) * in));
        ImU32 top = fx::Blend(U32(p.accent), IM_COL32_WHITE, 0.14f + 0.12f * lit), foot = fx::Blend(U32(p.accent), IM_COL32_BLACK, held ? 0.16f : 0.06f);
        fx::VGradient(dl, a, b, fx::Fade(top, in), fx::Fade(foot, in));
        dl->AddLine(ImVec2(a.x + 1, a.y + 0.5f), ImVec2(b.x - 1, a.y + 0.5f), IM_COL32(255, 255, 255, int(70 * in)), 1);
        ImGui::PushFont(bold_);
        ImVec2 ts = ImGui::CalcTextSize("Open a tab");
        dl->AddText(ImVec2(std::round(cx - ts.x / 2), std::round(a.y + (bs.y - ts.y) / 2) + (held ? 1 : 0)), U32(p.accentText, in), "Open a tab");
        ImGui::PopFont();
        y += 40 * k;
    }
    // In the browser: the desktop app to download, quieter than Open.
    if (const std::string dlFor = plat_->Download(); !dlFor.empty()) {
        y += 10 * k;
        const std::string label = "Download" + downloadText(dlFor);
        ImGui::PushFont(bold_);
        const ImVec2 ts = ImGui::CalcTextSize(label.c_str());
        ImGui::PopFont();
        const float iw = 14 * k, pad = 16 * k;
        ImVec2 bs(std::max(150 * k, ts.x + iw + 8 * k + 2 * pad), 34 * k), a(std::round(cx - bs.x / 2), std::round(y)), b(a.x + bs.x, a.y + bs.y);
        ImGui::SetCursorScreenPos(a);
        if (ImGui::InvisibleButton("##downloadbig", bs)) plat_->StartDownload();
        const bool held = ImGui::IsItemActive();
        const float lit = ease(ImGui::GetItemID(), ImGui::IsItemHovered() ? 1.0f : 0.0f, 16);
        fx::VGradient(dl, a, b, fx::Fade(fx::Blend(U32(p.frame), U32(p.hover), lit), in), fx::Fade(fx::Blend(U32(p.frame), U32(p.hover), held ? 1.0f : lit * 0.6f), in));
        dl->AddRect(a, b, fx::Fade(fx::Blend(U32(p.border), U32(p.accent), lit), in), 0, 0, 1);
        const float x0 = std::round(cx - (iw + 8 * k + ts.x) / 2), my = a.y + bs.y / 2 + (held ? 1 : 0);
        drawIcon(dl, Icon::Download, ImVec2(x0 + iw / 2, my), iw * 0.5f, fx::Fade(fx::Blend(U32(p.text), U32(p.accent), lit), in));
        ImGui::PushFont(bold_);
        dl->AddText(ImVec2(x0 + iw + 8 * k, std::round(my - ts.y / 2)), U32(p.text, in), label.c_str());
        ImGui::PopFont();
        if (ImGui::IsItemHovered()) tooltip("The desktop app: faster, opens your tab folders, and works offline");
        y += bs.y + 6 * k;
    }
    // Recent files.
    if (!recent.empty()) {
        const float rw = std::min(460 * k, size.x - 40 * k), rx = std::round(cx - rw / 2);
        y += 22 * k;
        dl->AddText(ui_, 12 * k, ImVec2(rx + 10 * k, y), U32(p.muted, in), "RECENT");
        const float labelW = ui_->CalcTextSizeA(12 * k, 1e9f, 0, "RECENT").x;
        ImU32 rule = U32(p.border, in);
        fx::HGradient(dl, ImVec2(rx + 20 * k + labelW, std::round(y + 7 * k)), ImVec2(rx + rw, std::round(y + 7 * k) + 1), rule, rule & ~IM_COL32_A_MASK);
        y += 24 * k;
        int n = 0;
        for (const std::string* r : recent) {
            ImVec2 a(rx, std::round(y)), b(rx + rw, std::round(y) + rowH);
            ImGui::SetCursorScreenPos(a);
            ImGui::PushID(n++);
            if (ImGui::InvisibleButton("##recent", ImVec2(rw, rowH))) Open(*r);
            const float lit = ease(ImGui::GetItemID(), ImGui::IsItemHovered() ? 1.0f : 0.0f, 22);
            ImGui::PopID();
            // Under the pointer: a wash of the accent, fading to the right.
            if (lit > 0) fx::HGradient(dl, a, b, U32(p.accent, 0.2f * lit), U32(p.accent, 0.03f * lit));
            const float ty = std::round(a.y + (rowH - ImGui::GetFontSize()) / 2);
            std::string ext = lowerExt(*r);
            if (!ext.empty()) ext = ext.substr(1);
            for (char& ch : ext) ch = char(std::toupper(static_cast<unsigned char>(ch)));
            const float es = ui_->CalcTextSizeA(12 * k, 1e9f, 0, ext.c_str()).x;
            dl->AddText(ui_, 12 * k, ImVec2(std::round(b.x - es - 10 * k), std::round(a.y + (rowH - 12 * k) / 2 - 1)), U32(p.muted, in), ext.c_str());
            ImVec4 clip(a.x, a.y, b.x - es - 22 * k, b.y);
            dl->AddText(nullptr, 0, ImVec2(a.x + 10 * k, ty), fx::Blend(U32(p.text, 0.86f * in), U32(p.text, in), lit), u8(fs::u8path(*r).stem()).c_str(), nullptr, 0, &clip);
            y += rowH;
        }
    }
    chromeShadow(dl, o, size);
    ImGui::EndChild();
}

void App::scoreHeader(ImDrawList* dl, ImVec2 o, float width) {
    if (view_.horizontal) return;
    const Palette& p = PaletteOf(state_.theme);
    const float k = state_.zoom * scale_;
    // Left-aligned with the music; the tuning is on the toolbar.
    float x = o.x + size::kLeft * k;
    float y = o.y + 22 * k;
    auto line = [&](ImFont* f, float size, const std::string& s, ImU32 col) {
        if (s.empty()) return;
        dl->AddText(f, size, ImVec2(x, y), col, s.c_str());
        y += f->CalcTextSizeA(size, 1e9f, 0, s.c_str()).y + 4 * k;
    };
    line(scoreBold_, 28 * k, score_.title.empty() ? u8(fs::u8path(path_).stem()) : score_.title, U32(p.ink));
    line(scoreFont_, 16 * k, score_.subtitle, U32(p.muted));
    std::string by = score_.artist;
    if (!score_.album.empty()) by += (by.empty() ? "" : "  \xC2\xB7  ") + score_.album;
    line(scoreFont_, 17 * k, by, U32(p.muted));
    std::string credits = creditsText();
    if (!credits.empty()) dl->AddText(scoreFont_, 13 * k, ImVec2(x, y + 4 * k), U32(p.muted), credits.c_str());
    (void)width;
}

std::string App::creditsText() const {
    std::string credits;
    if (!score_.music.empty()) credits = "Music by " + score_.music;
    if (!score_.words.empty() && score_.words != score_.music) credits += (credits.empty() ? "" : "   ") + std::string("Words by ") + score_.words;
    if (!score_.tab.empty()) credits += (credits.empty() ? "" : "   ") + std::string("Tab by ") + score_.tab;
    return credits;
}

void App::setHighway(bool on) {
    if (view_.highway == on) return;
    view_.highway = on;
    if (on) {
        editMode_ = false;
        pendingDigit_ = -1;
    } else if (loaded_ && !seq_.plays.empty()) {
        // Back on the score where the highway had got to.
        int play = std::max(0, seq_.PlayAt(player_.Position()));
        ensureVisible(seq_.plays[size_t(play)].bar, true);
    }
}

std::vector<int> App::highwayTracks() const {
    std::vector<int> out;
    for (int t = 0; t < int(score_.tracks.size()); t++) {
        const Track& tr = score_.tracks[size_t(t)];
        if (!tr.staves.empty() && (IsDrums(tr) || !tr.Main().tuning.empty())) out.push_back(t);
    }
    return out;
}

int App::highwayTrack() const {
    auto st = highwayTracks();
    if (std::find(st.begin(), st.end(), view_.highwayTrack) != st.end()) return view_.highwayTrack;
    for (const auto& v : view_.tracks)
        if (std::find(st.begin(), st.end(), v.track) != st.end()) return v.track;
    return st.empty() ? -1 : st.front();
}

// highwayTrackPicker puts the highway's tracks top left, one button each
// as the styles are top right; a list instead when they don't fit before
// right. Picking one changes only the highway, not the score's tracks.
void App::highwayTrackPicker(ImVec2 at, float right, int track) {
    const Palette& p = PaletteOf(state_.theme);
    const float k = scale_;
    auto st = highwayTracks();
    if (st.empty() || track < 0) return;
    auto nameOf = [&](int t) {
        const Track& tr = score_.tracks[size_t(t)];
        std::string n = tr.name.empty() ? "Track " + std::to_string(t + 1) : tr.name;
        if (n.size() > 32) n = n.substr(0, 30) + "\xE2\x80\xA6";
        return n;
    };
    std::vector<std::string> labels;
    float tw = 0;
    for (int t : st) {
        labels.push_back(nameOf(t) + "##hwt" + std::to_string(t));
        tw += ImGui::CalcTextSize(labels.back().c_str(), nullptr, true).x + 20 * k;
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    auto frame = [&](float w) { floatFrame(dl, ImVec2(at.x - 1, at.y - 1), ImVec2(at.x + w + 1, at.y + ImGui::GetFontSize() + 14 * k + 1)); };
    const char* tip = "The track on the highway (Tab / Shift+Tab: next / previous)";
    if (st.size() == 1 || at.x + tw <= right) {
        frame(tw);
        ImGui::SetCursorScreenPos(at);
        for (size_t i = 0; i < st.size(); i++) {
            if (i) ImGui::SameLine(0, 0);
            if (pill(labels[i].c_str(), st[i] == track, st.size() > 1 ? tip : nullptr)) view_.highwayTrack = st[i];
        }
        return;
    }
    // Too many to fit: the one shown, and a list.
    std::string label = nameOf(track) + "      ##hwtl";
    float w = ImGui::CalcTextSize(label.c_str(), nullptr, true).x + 20 * k;
    frame(w);
    ImGui::SetCursorScreenPos(at);
    if (pill(label.c_str(), true, tip)) ImGui::OpenPopup("hwtracks");
    ImVec2 c(at.x + w - 14 * k, at.y + (ImGui::GetFontSize() + 14 * k) / 2);
    dl->AddTriangleFilled(ImVec2(c.x - 4 * k, c.y - 2 * k), ImVec2(c.x + 4 * k, c.y - 2 * k), ImVec2(c.x, c.y + 3 * k), U32(p.text, 0.8f));
    ImGui::SetNextWindowPos(ImVec2(at.x - 1, at.y + ImGui::GetFontSize() + 18 * k), ImGuiCond_Appearing);
    popupFade("hwtracks");
    if (!ImGui::BeginPopup("hwtracks")) {
        popupClosed("hwtracks");
        return;
    }
    popupBegun("hwtracks");
    for (int t : st) {
        const Track& tr = score_.tracks[size_t(t)];
        std::string row = nameOf(t) + "##hwr" + std::to_string(t);
        if (ImGui::Selectable(row.c_str(), t == track, 0, ImVec2(220 * k, 0))) view_.highwayTrack = t;
        ImGui::SameLine(230 * k);
        ImGui::TextColored(p.muted, "%s", IsDrums(tr) ? "Drums" : instrumentName(tr.program));
    }
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}

void App::pianoView(ImVec2 size, int track) {
    const Palette& p = PaletteOf(state_.theme);
    const float k = scale_;
    if (track != pianoTrack_ || pianoStamp_ != seqStamp_) {
        piano_ = BuildPianoRoll(score_, seq_, track);
        pianoTrack_ = track;
        pianoStamp_ = seqStamp_;
    }
    double pos = smoothPosition();
    PianoDraw d;
    d.roll = &piano_;
    d.now = pos;
    d.ahead = double(state_.highwayAhead) * speed_;
    double a = 0, b = 0;
    d.selection = selectionSpan(a, b);
    d.selA = a;
    d.selB = b;
    d.looping = loop_;
    d.names = state_.highwayNotes;
    d.inverse = state_.pianoInverse;
    d.label = ui_;
    d.number = highwaySmall_ ? highwaySmall_ : scoreBold_;
    d.k = k;
    d.theme = state_.theme;
    // For the overview strip: where we are, and the bars coming down.
    vs_.cursorTick = (player_.Playing() || pos > 0.001) && !seq_.plays.empty() ? seq_.WrittenTick(score_, pos) : -1;
    if (!seq_.plays.empty()) {
        hwFirstBar_ = seq_.plays[size_t(std::max(0, seq_.PlayAt(pos)))].bar;
        hwLastBar_ = seq_.plays[size_t(std::max(0, seq_.PlayAt(std::min(seq_.length, pos + d.ahead))))].bar;
    }
    ImVec2 at = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DrawPiano(dl, at, size, d);
    // Notes and View, top right, as on the highway.
    {
        const float notesW = ImGui::CalcTextSize("Notes").x + 20 * k, viewW = ImGui::CalcTextSize("View    ").x + 20 * k, gap = 9 * k;
        const float w = notesW + gap + viewW, ph = ImGui::GetFontSize() + 14 * k;
        hwStyleW_ = w;
        ImVec2 pa(std::round(at.x + size.x - w - 14 * k), std::round(at.y + 10 * k));
        floatFrame(dl, ImVec2(pa.x - 1, pa.y - 1), ImVec2(pa.x + notesW + 1, pa.y + ph + 1));
        floatFrame(dl, ImVec2(pa.x + notesW + gap - 1, pa.y - 1), ImVec2(pa.x + w + 1, pa.y + ph + 1));
        ImGui::SetCursorScreenPos(pa);
        if (pill("Notes##pn", state_.highwayNotes, "Note names on the notes (N)")) state_.highwayNotes = !state_.highwayNotes;
        ImGui::SameLine(0, gap);
        const bool viewOpen = ImGui::IsPopupOpen("pnview");
        if (pill("View    ##pv", viewOpen, "How far ahead, key colours")) ImGui::OpenPopup("pnview");
        ImVec2 c(std::round(pa.x + w - 13 * k), std::round(pa.y + ph / 2));
        dl->AddTriangleFilled(ImVec2(c.x - 4 * k, c.y - 2 * k), ImVec2(c.x + 4 * k, c.y - 2 * k), ImVec2(c.x, c.y + 3 * k), U32(viewOpen ? p.accent : p.muted));
        ImGui::SetNextWindowPos(ImVec2(pa.x + w + 1, pa.y + ph + 5 * k), ImGuiCond_Appearing, ImVec2(1, 0));
        popupFade("pnview");
        if (!ImGui::BeginPopup("pnview")) {
            popupClosed("pnview");
        } else {
            popupBegun("pnview");
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8 * k, 8 * k));
            ImGui::TextDisabled("Shows ahead (Ctrl+wheel)");
            slider("##pa", &state_.highwayAhead, 0.8f, 6.0f, 220 * k, U32(p.accent));
            ImGui::SameLine(0, 10 * k);
            ImGui::AlignTextToFramePadding();
            ImGui::Text("%.1f s", state_.highwayAhead);
            check("Inverse key colours (dark keyboard)", &state_.pianoInverse);
            ImGui::TextDisabled("Colours");
            colourGrid({{HandKey(0), {HandColour(0, state_.theme), "Right hand"}}, {HandKey(1), {HandColour(1, state_.theme), "Left hand"}}}, 2);
            ImGui::PopStyleVar();
            ImGui::EndPopup();
            ImGui::PopStyleVar();
        }
    }
    // The wheel moves through the song a beat at a time; Ctrl+wheel shows
    // more or less of what's coming.
    ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsWindowHovered() && io.MouseWheel != 0) {
        if (io.KeyCtrl) {
            float f = io.MouseWheel > 0 ? 1.1f : 1 / 1.1f;
            state_.highwayAhead = std::clamp(state_.highwayAhead / f, 0.8f, 6.0f);
        } else {
            double beat = std::max(0.05, seq_.BeatSecAt(score_, player_.Position()));
            player_.Seek(std::clamp(player_.Position() - double(io.MouseWheel) * beat, 0.0, seq_.length));
        }
    }
    chromeShadow(dl, at, size);
    highwayTrackPicker(ImVec2(std::round(at.x + 14 * k), std::round(at.y + 10 * k)), at.x + size.x - hwStyleW_ - 28 * k, track);
}

void App::drumView(ImVec2 size, int track) {
    const Palette& p = PaletteOf(state_.theme);
    const float k = scale_;
    if (track != drumTrack_ || drumStamp_ != seqStamp_ || drumLeft_ != state_.drumsLeftHanded) {
        drums_ = BuildDrumChart(score_, seq_, track, state_.drumsLeftHanded);
        drumTrack_ = track;
        drumStamp_ = seqStamp_;
        drumLeft_ = state_.drumsLeftHanded;
    }
    double pos = smoothPosition();
    DrumDraw d;
    d.chart = &drums_;
    d.now = pos;
    d.ahead = double(state_.highwayAhead) * speed_;
    d.speed = speed_;
    double a = 0, b = 0;
    d.selection = selectionSpan(a, b);
    d.selA = a;
    d.selB = b;
    d.looping = loop_;
    d.names = state_.highwayNotes;
    d.splitKick = state_.drumsSplitKick;
    d.spread = state_.drumsWidth;
    d.label = ui_;
    d.number = highwaySmall_ ? highwaySmall_ : scoreBold_;
    d.k = k;
    d.theme = state_.theme;
    // For the overview strip: where we are, and the bars coming down.
    vs_.cursorTick = (player_.Playing() || pos > 0.001) && !seq_.plays.empty() ? seq_.WrittenTick(score_, pos) : -1;
    if (!seq_.plays.empty()) {
        hwFirstBar_ = seq_.plays[size_t(std::max(0, seq_.PlayAt(pos)))].bar;
        hwLastBar_ = seq_.plays[size_t(std::max(0, seq_.PlayAt(std::min(seq_.length, pos + d.ahead))))].bar;
    }
    ImVec2 at = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    DrawDrums(dl, at, size, d);
    // Notes and View, top right, as on the highway.
    {
        const float notesW = ImGui::CalcTextSize("Notes").x + 20 * k, viewW = ImGui::CalcTextSize("View    ").x + 20 * k, gap = 9 * k;
        const float w = notesW + gap + viewW, ph = ImGui::GetFontSize() + 14 * k;
        hwStyleW_ = w;
        ImVec2 pa(std::round(at.x + size.x - w - 14 * k), std::round(at.y + 10 * k));
        floatFrame(dl, ImVec2(pa.x - 1, pa.y - 1), ImVec2(pa.x + notesW + 1, pa.y + ph + 1));
        floatFrame(dl, ImVec2(pa.x + notesW + gap - 1, pa.y - 1), ImVec2(pa.x + w + 1, pa.y + ph + 1));
        ImGui::SetCursorScreenPos(pa);
        if (pill("Notes##dn", state_.highwayNotes, "Each piece's name on its notes (N)")) state_.highwayNotes = !state_.highwayNotes;
        ImGui::SameLine(0, gap);
        const bool viewOpen = ImGui::IsPopupOpen("drview");
        if (pill("View    ##dv", viewOpen, "How far ahead, which way round the kit is")) ImGui::OpenPopup("drview");
        ImVec2 c(std::round(pa.x + w - 13 * k), std::round(pa.y + ph / 2));
        dl->AddTriangleFilled(ImVec2(c.x - 4 * k, c.y - 2 * k), ImVec2(c.x + 4 * k, c.y - 2 * k), ImVec2(c.x, c.y + 3 * k), U32(viewOpen ? p.accent : p.muted));
        ImGui::SetNextWindowPos(ImVec2(pa.x + w + 1, pa.y + ph + 5 * k), ImGuiCond_Appearing, ImVec2(1, 0));
        popupFade("drview");
        if (!ImGui::BeginPopup("drview")) {
            popupClosed("drview");
        } else {
            popupBegun("drview");
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8 * k, 8 * k));
            ImGui::TextDisabled("Shows ahead (Ctrl+wheel)");
            slider("##da", &state_.highwayAhead, 0.8f, 6.0f, 220 * k, U32(p.accent));
            ImGui::SameLine(0, 10 * k);
            ImGui::AlignTextToFramePadding();
            ImGui::Text("%.1f s", state_.highwayAhead);
            ImGui::TextDisabled("Kit width");
            slider("##dw", &state_.drumsWidth, 0.6f, 1.6f, 220 * k, U32(p.accent));
            ImGui::SameLine(0, 10 * k);
            ImGui::AlignTextToFramePadding();
            ImGui::Text("%d%%", int(std::lround(state_.drumsWidth * 100)));
            check("Left-handed kit", &state_.drumsLeftHanded);
            check("Split double kick", &state_.drumsSplitKick);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("With two pedals, each foot's kicks on its own half of the lanes.");
            ImGui::TextDisabled("Colours");
            {
                // The kit's pieces, as they stand left to right, the kick last.
                std::vector<const KitPiece*> order;
                for (const auto& kp : drums_.kit.pieces) order.push_back(&kp);
                std::stable_sort(order.begin(), order.end(), [](const KitPiece* a, const KitPiece* b) {
                    return (a->piece == Piece::Kick) != (b->piece == Piece::Kick) ? b->piece == Piece::Kick : a->x < b->x;
                });
                std::vector<std::pair<std::string, std::pair<ImVec4, std::string>>> items;
                for (const KitPiece* kp : order) items.push_back({DrumColourKey(kp->piece), {PieceColour(kp->piece, state_.theme), kp->label}});
                colourGrid(items, 4);
            }
            ImGui::PopStyleVar();
            ImGui::EndPopup();
            ImGui::PopStyleVar();
        }
    }
    // The wheel moves through the song a beat at a time; Ctrl+wheel shows
    // more or less of what's coming.
    ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsWindowHovered() && io.MouseWheel != 0) {
        if (io.KeyCtrl) {
            float f = io.MouseWheel > 0 ? 1.1f : 1 / 1.1f;
            state_.highwayAhead = std::clamp(state_.highwayAhead / f, 0.8f, 6.0f);
        } else {
            double beat = std::max(0.05, seq_.BeatSecAt(score_, player_.Position()));
            player_.Seek(std::clamp(player_.Position() - double(io.MouseWheel) * beat, 0.0, seq_.length));
        }
    }
    chromeShadow(dl, at, size);
    highwayTrackPicker(ImVec2(std::round(at.x + 14 * k), std::round(at.y + 10 * k)), at.x + size.x - hwStyleW_ - 28 * k, track);
}

void App::highwayView(ImVec2 size) {
    SetChosenColours(state_.colours);  // the colours picked in the View lists
    const Palette& p = PaletteOf(state_.theme);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, U32(p.paper));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::BeginChild("highway", size, 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoMove);
    ImGui::PopStyleVar();
    int track = highwayTrack();
    if (track >= 0 && (IsDrums(score_.tracks[size_t(track)]) || IsKeyboard(score_.tracks[size_t(track)]))) {
        if (IsDrums(score_.tracks[size_t(track)])) drumView(size, track);
        else pianoView(size, track);
        ImGui::EndChild();
        ImGui::PopStyleColor();
        return;
    }
    // A split eight-string's other half, joined on if wanted.
    bool named = false;
    int partner = PairTrack(score_, track, &named);
    int pair = partner >= 0 && (view_.highwayPair == 1 || (view_.highwayPair == 0 && named)) ? partner : -1;
    bool fresh = track != hwTrack_ || hwStamp_ != seqStamp_ || pair != hw_.pair;
    if (fresh) {
        hw_ = BuildHighway(score_, seq_, track, pair);
        hwTrack_ = track;
        hwStamp_ = seqStamp_;
    }
    double pos = smoothPosition();
    float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.0f, 0.1f);
    HighwayDraw d;
    d.hw = &hw_;
    d.now = pos;
    // Notes take the same real time to come down at any speed; zooming in
    // shows less of the song, spread further apart. Fast runs are spread
    // out too, eased so the highway doesn't lurch.
    // The scrolling staff is wider than the highway is deep: it shows more.
    double base = (state_.highwayStyle == 2 ? 3.0 / state_.scrollSpeed : double(state_.highwayAhead)) * speed_;
    double a = 0, b = 0;
    d.selection = selectionSpan(a, b);
    d.selA = a;
    d.selB = b;
    d.looping = loop_;
    bool looped = d.looping && d.selection && b > a + 0.05;  // as DrawHighway has it
    double loopA = looped ? a : 0, loopB = looped ? b : 0;
    double ahead = LookAhead(hw_, pos, base, loopA, loopB);
    if (fresh || hwAhead_ <= 0 || hwAhead_ > base || hwAhead_ < base * 0.6) hwAhead_ = ahead;
    hwAhead_ += (ahead - hwAhead_) * std::min(1.0f, dt * 1.5f);
    d.ahead = hwAhead_;
    // For the overview strip: where we are, and the bars coming down.
    vs_.cursorTick = (player_.Playing() || pos > 0.001) && !seq_.plays.empty() ? seq_.WrittenTick(score_, pos) : -1;
    if (!seq_.plays.empty()) {
        hwFirstBar_ = seq_.plays[size_t(std::max(0, seq_.PlayAt(pos)))].bar;
        hwLastBar_ = seq_.plays[size_t(std::max(0, seq_.PlayAt(std::min(seq_.length, pos + d.ahead))))].bar;
    }
    d.fret = highwaySmall_ ? highwaySmall_ : scoreBold_;
    d.fretLarge = highwayFont_;
    d.label = ui_;
    d.k = scale_;
    d.theme = state_.theme;
    d.fretboard = state_.highwayStyle == 1;
    d.depth = state_.highwayDepth;
    d.flip = state_.highwayFlip;
    d.notes = state_.highwayNotes;
    d.scroll = state_.highwayStyle == 2;
    if (d.fretboard) {
        // The frets shown follow the hand: all the notes in view if they
        // fit, eased so the neck glides rather than jumps, and left
        // alone while a run stays inside them. A loop is taken whole, so
        // the neck keeps still for a lick being practised.
        float lo = 0, hi = 0;
        double to = pos + (looped ? std::max(d.ahead, b - a) : d.ahead);
        bool found = FretWindow(hw_, pos - 0.05, to, lo, hi, loopA, loopB);
        // In a rest, the neck gets ready for where the next note is.
        if (!found && !looped)
            if (const Gem* next = NextGem(hw_, pos)) found = FretWindow(hw_, next->sec, next->sec + d.ahead, lo, hi);
        bool unset = fresh || hwWantHi_ <= hwWantLo_;
        if (found) {
            if (unset) hwWantLo_ = hwWantHi_ = 0;
            FollowFrets(lo, hi, hwWantLo_, hwWantHi_);
        }
        if (hwWantHi_ > hwWantLo_) {
            float ease = std::min(1.0f, dt * 3.5f);
            if (unset || std::fabs(hwWantLo_ - hwLo_) > 14) ease = 1;
            hwLo_ += (hwWantLo_ - hwLo_) * ease;
            hwHi_ += (hwWantHi_ - hwHi_) * ease;
        }
        d.fretLo = hwLo_;
        d.fretHi = hwHi_;
    } else {
        hwWantLo_ = hwWantHi_ = 0;  // back on the fretboard, the neck starts where the notes are
    }
    ImVec2 at = ImGui::GetCursorScreenPos();
    DrawHighway(ImGui::GetWindowDrawList(), at, size, d);
    // The style, top right.
    {
        const float k = scale_;
        static const char* names[3] = {"Lanes##hs", "Fretboard##hs", "Scroll##hs"};
        static const char* tips[3] = {"A lane per string, as in Guitar Hero (Shift+H)", "Notes at their fret and string, as in Rocksmith (Shift+H)",
                                      "A tab staff scrolling past a play line, as in a classic rhythm game (Shift+H)"};
        float sw = 0;
        for (const char* nm : names) sw += ImGui::CalcTextSize(nm, nullptr, true).x + 20 * k;
        // The three styles are one control, as the views on the toolbar
        // are; Notes and View are a button each beside it.
        const float notesW = ImGui::CalcTextSize("Notes").x + 20 * k, viewW = ImGui::CalcTextSize("View    ").x + 20 * k, gap = 9 * k;
        const float w = sw + gap + notesW + gap + viewW, ph = ImGui::GetFontSize() + 14 * k;
        hwStyleW_ = w;
        ImVec2 pa(std::round(at.x + size.x - w - 14 * k), std::round(at.y + 10 * k));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        auto frame = [&](float x, float fw) { floatFrame(dl, ImVec2(x - 1, pa.y - 1), ImVec2(x + fw + 1, pa.y + ph + 1)); };
        frame(pa.x, sw);
        frame(pa.x + sw + gap, notesW);
        frame(pa.x + sw + gap + notesW + gap, viewW);
        ImGui::SetCursorScreenPos(pa);
        for (int i = 0; i < 3; i++) {
            if (i) ImGui::SameLine(0, 0);
            if (pill(names[i], state_.highwayStyle == i, tips[i])) state_.highwayStyle = i;
        }
        ImGui::SameLine(0, gap);
        if (pill("Notes##hn", state_.highwayNotes, "Note names on the notes in place of frets (N)")) state_.highwayNotes = !state_.highwayNotes;
        ImGui::SameLine(0, gap);
        // View opens a list: an arrow says so, as on the track list.
        const bool viewOpen = ImGui::IsPopupOpen("hwview");
        if (pill("View    ##hv", viewOpen, "How far ahead, perspective, strings")) ImGui::OpenPopup("hwview");
        {
            ImVec2 c(std::round(pa.x + w - 13 * k), std::round(pa.y + ph / 2));
            dl->AddTriangleFilled(ImVec2(c.x - 4 * k, c.y - 2 * k), ImVec2(c.x + 4 * k, c.y - 2 * k), ImVec2(c.x, c.y + 3 * k), U32(viewOpen ? p.accent : p.muted));
        }
        ImGui::SetNextWindowPos(ImVec2(pa.x + w + 1, pa.y + ph + 5 * k), ImGuiCond_Appearing, ImVec2(1, 0));
        popupFade("hwview");
        if (!ImGui::BeginPopup("hwview")) {
            popupClosed("hwview");
        } else {
            popupBegun("hwview");
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8 * k, 8 * k));
            auto beside = [&](const char* fmt, float v) {
                ImGui::SameLine(0, 10 * k);
                ImGui::AlignTextToFramePadding();
                ImGui::Text(fmt, v);
            };
            if (state_.highwayStyle == 2) {
                ImGui::TextDisabled("Scroll speed (Ctrl+wheel)");
                slider("##ss", &state_.scrollSpeed, 0.4f, 3.0f, 220 * k, U32(p.accent));
                beside("%.1f\xC3\x97", state_.scrollSpeed);
            } else {
                ImGui::TextDisabled("Shows ahead (Ctrl+wheel)");
                slider("##ha", &state_.highwayAhead, 0.8f, 6.0f, 220 * k, U32(p.accent));
                beside("%.1f s", state_.highwayAhead);
                ImGui::TextDisabled("Perspective");
                slider("##hd", &state_.highwayDepth, 1.5f, 10.0f, 220 * k, U32(p.accent));
                ImGui::SameLine(0, 10 * k);
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(state_.highwayDepth < 3 ? "gentle" : state_.highwayDepth < 6 ? "medium" : "steep");
            }
            ImGui::Dummy(ImVec2(230 * k + ImGui::CalcTextSize("medium").x, 0));
            const char* flipText = state_.highwayStyle == 0 ? "Lowest string on the right" : state_.highwayStyle == 1 ? "Lowest string at the bottom (as tab)"
                                                                                                                 : "Lowest string at the top";
            check(flipText, &state_.highwayFlip);
            ImGui::TextDisabled("Colours");
            {
                // The strings, highest first as in tab, named by their tuning.
                std::vector<std::pair<std::string, std::pair<ImVec4, std::string>>> items;
                const int n = hw_.strings;
                for (int s = n; s >= 1; s--) {
                    std::string name = size_t(s - 1) < hw_.tuning.size() ? NoteName(hw_.tuning[size_t(s - 1)], true) : std::to_string(s);
                    items.push_back({StringKey(StringSlot(s, n)), {LaneColour(s, n, state_.theme), name}});
                }
                colourGrid(items, n > 6 ? 4 : 3);
            }
            if (partner >= 0) {
                const Track& pt = score_.tracks[size_t(partner)];
                std::string lbl = "Join with \"" + (pt.name.empty() ? "Track " + std::to_string(partner + 1) : pt.name) + "\" as one " +
                                  std::to_string(score_.tracks[size_t(track)].Main().Strings() + 1) + "-string";
                bool on = pair >= 0;
                if (check(lbl.c_str(), &on)) view_.highwayPair = on ? 1 : 2;
            }
            ImGui::PopStyleVar();
            ImGui::EndPopup();
            ImGui::PopStyleVar();
        }
    }
    // The wheel moves through the song a beat at a time; Ctrl+wheel shows
    // more or less of what's coming.
    ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsWindowHovered() && io.MouseWheel != 0) {
        if (io.KeyCtrl) {
            // Up shows less, spread wider; in the scroll, runs it faster.
            float f = io.MouseWheel > 0 ? 1.1f : 1 / 1.1f;
            if (state_.highwayStyle == 2) state_.scrollSpeed = std::clamp(state_.scrollSpeed * f, 0.4f, 3.0f);
            else state_.highwayAhead = std::clamp(state_.highwayAhead / f, 0.8f, 6.0f);
        } else {
            double beat = std::max(0.05, seq_.BeatSecAt(score_, player_.Position()));
            player_.Seek(std::clamp(player_.Position() - double(io.MouseWheel) * beat, 0.0, seq_.length));
        }
    }
    chromeShadow(ImGui::GetWindowDrawList(), at, size);
    highwayTrackPicker(ImVec2(std::round(at.x + 14 * scale_), std::round(at.y + 10 * scale_)),
                       at.x + size.x - hwStyleW_ - 28 * scale_, track);
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

// smoothPosition is the player's position for drawing. The audio thread moves
// it a whole buffer at a time, so between moves it's carried on at the playing
// speed and pulled gently towards the real one; seeks and loops snap to it.
double App::smoothPosition() {
    double pos = player_.Position(), dt = std::clamp(now_ - shownAt_, 0.0, 0.1);
    shownAt_ = now_;
    if (!player_.Playing() || player_.CountingIn()) return shownPos_ = pos;
    // What's heard now, not what's just been rendered.
    pos = std::max(0.0, pos - player_.Latency() * speed_);
    double shown = shownPos_ + dt * speed_, err = pos - shown;
    if (std::fabs(err) > 0.15) shown = pos;
    else shown += err * std::min(1.0, dt * 10);
    return shownPos_ = shown;
}

void App::scoreView(ImVec2 size) {
    const Palette& p = PaletteOf(state_.theme);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, U32(p.paper));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::BeginChild("score", size, 0, ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoMove);
    ImGui::PopStyleVar();
    const float k = state_.zoom * scale_;
    float viewW = ImGui::GetContentRegionAvail().x;
    float width = view_.horizontal ? 1e9f : std::max(300.0f * scale_, viewW);
    if (layoutDirty_ || std::fabs(width - layoutWidth_) > 0.5f || layoutZoom_ != state_.zoom) relayout(width);
    if (followSystem_ == -2) {
        ensureVisible(caret_.bar, true);
        seekTick(score_.masterBars[size_t(caret_.bar)].start);
        followSystem_ = -1;
    }
    if (wantScrollY_ >= 0) {
        ImGui::SetScrollY(wantScrollY_);
        wantScrollY_ = -1;
        glideY_ = -1;
    }
    // Following the playing line glides to the next line over a moment,
    // so the eye can follow it; a jump of more than a screen or two snaps.
    if (glideY_ >= 0) {
        float cur = ImGui::GetScrollY(), target = std::min(glideY_, ImGui::GetScrollMaxY());
        float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.0f, 0.1f);
        if (std::fabs(target - cur) < 1 || std::fabs(target - cur) > 2.5f * ImGui::GetWindowHeight()) {
            ImGui::SetScrollY(target);
            glideY_ = -1;
        } else {
            ImGui::SetScrollY(cur + (target - cur) * std::min(1.0f, dt * 14));
        }
    }
    if (wantScrollX_ >= 0) {
        ImGui::SetScrollX(wantScrollX_);
        wantScrollX_ = -1;
    }
    scoreScrollY_ = ImGui::GetScrollY();
    scoreScrollX_ = ImGui::GetScrollX();
    scoreViewH_ = ImGui::GetWindowHeight();
    scoreViewW_ = ImGui::GetWindowWidth();
    float header = headerHeight();
    ImVec2 origin = ImGui::GetCursorScreenPos();
    scoreOrigin_ = ImVec2(origin.x, origin.y + header);
    ImGui::Dummy(ImVec2(std::max(layout_.width, 10.0f), header + layout_.height + 60 * k));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    scoreHeader(dl, origin, viewW);

    // The cursor: where playing is, as a written tick.
    double pos = smoothPosition();
    vs_.cursorTick = (player_.Playing() || pos > 0.001) && !seq_.plays.empty() ? seq_.WrittenTick(score_, pos) : -1;
    vs_.playing = player_.Playing();
    vs_.showCaret = editMode_;
    vs_.caret = caret_;
    // A digit just typed waits a moment for a second one.
    vs_.caretWait = editMode_ && pendingDigit_ >= 0 ? float(std::clamp(1 - (now_ - pendingDigitAt_) / kDigitWait, 0.0, 1.0)) : 0;
    if (vs_.caretWait > 0) moving_ = true;
    // The caret glides to where it's moved to rather than jumping there
    // (within a line; onto another line it's simply there).
    vs_.caretDX = vs_.caretDY = 0;
    if (editMode_) {
        ImVec2 target = caretPoint();
        const int sys = layout_.SystemOf(caret_.bar);
        if (target.x < 0 || sys != caretSystem_ || caretShown_.x < 0) caretShown_ = target;
        caretSystem_ = sys;
        if (target.x >= 0) {
            const float step = std::min(1.0f, std::clamp(ImGui::GetIO().DeltaTime, 0.0f, 0.1f) * 32);
            caretShown_.x += (target.x - caretShown_.x) * step;
            caretShown_.y += (target.y - caretShown_.y) * step;
            if (std::fabs(target.x - caretShown_.x) < 0.5f && std::fabs(target.y - caretShown_.y) < 0.5f) caretShown_ = target;
            else moving_ = true;
            vs_.caretDX = caretShown_.x - target.x;
            vs_.caretDY = caretShown_.y - target.y;
        }
    } else {
        caretShown_ = ImVec2(-1, -1);
    }

    ViewStyle st;
    st.bg = U32(p.paper);
    st.text = U32(p.ink);
    st.muted = U32(p.muted);
    st.line = U32(p.staff);
    st.accent = U32(p.accent);
    st.accentSoft = U32(p.accent, 0.18f);
    st.select = U32(p.select);
    st.warn = U32(p.warn);
    // Fret numbers bold and a size up, so they read at a glance.
    st.fret = scoreBold_;
    st.fretSize = 15.5f * k;
    st.label = scoreFont_;
    st.labelSize = 11 * k;
    st.bold = scoreBold_;
    st.boldSize = 13 * k;
    st.music = music_;
    st.scale = k;
    st.glow = state_.theme == Theme::Light ? 0.4f : 1.0f;
    ImVec2 clipMin = ImGui::GetWindowPos(), clipMax(clipMin.x + scoreViewW_, clipMin.y + scoreViewH_);
    vs_.visX0 = clipMin.x - scoreOrigin_.x - 40 * k;
    vs_.visX1 = clipMax.x - scoreOrigin_.x + 40 * k;
    for (size_t si = 0; si < layout_.systems.size(); si++) {
        const System& sys = layout_.systems[si];
        float top = scoreOrigin_.y + sys.y, bottom = top + sys.height;
        if (bottom < clipMin.y - 20 || top > clipMax.y + 20) continue;
        DrawSystem(dl, scoreOrigin_, score_, layout_, int(si), st, vs_);
    }
    // One long line, scrolled along: the rows' names stay at the left.
    if (view_.horizontal && !layout_.systems.empty() && scoreScrollX_ > 4 * k) {
        const System& sys = layout_.systems[0];
        float gx = clipMin.x, gw = 0;
        for (const auto& r : sys.rows) {
            const Track& t = score_.tracks[size_t(r.track)];
            std::string name = t.shortName.empty() ? t.name : t.shortName;
            if (name.size() > 14) name = name.substr(0, 14);
            gw = std::max(gw, ImGui::CalcTextSize(name.c_str()).x);
        }
        gw += 34 * k;
        float sysTop = scoreOrigin_.y + sys.y;
        // The names' ground floats over the score: it throws a soft
        // shadow to its right rather than ending in a hard line.
        dl->AddRectFilled(ImVec2(gx, sysTop), ImVec2(gx + gw, sysTop + sys.height), U32(p.paper));
        fx::HGradient(dl, ImVec2(gx + gw, sysTop), ImVec2(gx + gw + 14 * k, sysTop + sys.height), IM_COL32(0, 0, 0, int(255 * ShadowOf(state_.theme) * 0.6f)), IM_COL32(0, 0, 0, 0));
        dl->AddLine(ImVec2(gx + gw, sysTop), ImVec2(gx + gw, sysTop + sys.height), U32(p.staff, 0.6f), 1);
        for (size_t ri = 0; ri < sys.rows.size(); ri++) {
            const Row& r = sys.rows[ri];
            const Track& t = score_.tracks[size_t(r.track)];
            float y0 = sysTop + r.y + r.top, y1 = sysTop + r.y + r.Bottom(), ym = std::round((y0 + y1) / 2);
            // Each row is washed with its track's colour, as in the
            // mixer, with a dot of it by the name.
            const ImU32 tc = U32(trackColour(t));
            fx::HGradient(dl, ImVec2(gx, y0 - 5 * k), ImVec2(gx + gw, y1 + 5 * k), fx::Fade(tc, state_.theme == Theme::Light ? 0.12f : 0.16f), tc & ~IM_COL32_A_MASK);
            if (ri > 0 && sys.rows[ri - 1].track == r.track) {
                const char* kind = r.kind == RowKind::Tab ? "TAB" : "";
                if (*kind) dl->AddText(ImVec2(gx + 22 * k, ym - ImGui::GetFontSize() / 2), U32(p.muted), kind);
                continue;
            }
            std::string name = t.shortName.empty() ? t.name : t.shortName;
            if (name.empty()) name = "Track " + std::to_string(r.track + 1);
            if (name.size() > 14) name = name.substr(0, 14);
            dl->AddCircleFilled(ImVec2(gx + 12 * k, ym), 3.5f * k, tc, 14);
            dl->AddText(ImVec2(gx + 22 * k, ym - ImGui::GetFontSize() / 2), U32(p.ink), name.c_str());
        }
    }
    scoreMouse(scoreOrigin_, ImGui::IsWindowHovered());

    // Follow the cursor while playing.
    // While playing, the playing bar stays in view: scrolled away from, it's
    // brought back as soon as the wheel or scroll bar stops.
    const bool userScrolling = now_ - lastUserScroll_ < 0.8 || ImGui::IsMouseDragging(ImGuiMouseButton_Left);
    if (player_.Playing() && vs_.cursorTick >= 0 && !userScrolling) {
        int bar = barOfTick(int(vs_.cursorTick));
        int si = layout_.SystemOf(bar);
        if (view_.horizontal) {
            const BarBox* b = layout_.Box(bar);
            if (b) {
                const auto& mb = score_.masterBars[size_t(bar)];
                float x = b->XAt(int(vs_.cursorTick) - mb.start, mb.Duration());
                if (x < scoreScrollX_ + scoreViewW_ * 0.1f || x > scoreScrollX_ + scoreViewW_ * 0.7f)
                    ImGui::SetScrollX(std::max(0.0f, x - scoreViewW_ * 0.25f));
            }
        } else if (si >= 0) {
            const System& sys = layout_.systems[size_t(si)];
            float top = header + sys.y, bottom = top + sys.height;
            bool outOfView = top < scoreScrollY_ - 1 || std::min(bottom, top + scoreViewH_ * 0.8f) > scoreScrollY_ + scoreViewH_ + 1;
            const bool moved = si != followSystem_;
            followSystem_ = si;
            bool nextVisible = true;
            if (si + 1 < int(layout_.systems.size())) {
                const System& n = layout_.systems[size_t(si + 1)];
                nextVisible = header + n.y + n.height <= scoreScrollY_ + scoreViewH_;
            }
            if (outOfView || (moved && (bottom > scoreScrollY_ + scoreViewH_ || !nextVisible)))
                glideY_ = std::max(0.0f, top - std::min(scoreViewH_ * 0.12f, 40 * k));
            // A line wider than the window (a dense bar zoomed in) scrolls
            // along with the playing note.
            if (layout_.width > scoreViewW_) {
                const BarBox* bb = layout_.Box(bar);
                if (bb) {
                    const auto& mb = score_.masterBars[size_t(bar)];
                    float x = bb->XAt(int(vs_.cursorTick) - mb.start, mb.Duration());
                    if (x < scoreScrollX_ + 20 * k || x > scoreScrollX_ + scoreViewW_ - 60 * k)
                        ImGui::SetScrollX(std::clamp(x - scoreViewW_ * 0.3f, 0.0f, ImGui::GetScrollMaxX()));
                }
            } else if (scoreScrollX_ > 0) {
                ImGui::SetScrollX(0);
            }
        }
    }
    if (ImGui::IsWindowHovered() && ImGui::GetIO().MouseWheel != 0 && !ImGui::GetIO().KeyCtrl) {
        lastUserScroll_ = now_;
        glideY_ = -1;
        // One long line: the wheel scrolls along it.
        if (view_.horizontal && !ImGui::GetIO().KeyShift)
            ImGui::SetScrollX(std::clamp(ImGui::GetScrollX() - ImGui::GetIO().MouseWheel * 120 * k, 0.0f, ImGui::GetScrollMaxX()));
    }
    // Paging keys, when nothing else wants them.
    if (pageKey_ != 0) {
        lastUserScroll_ = now_;
        if (view_.horizontal) {
            float x = pageKey_ == 2 ? ImGui::GetScrollMaxX() : pageKey_ == -2 ? 0 : ImGui::GetScrollX() + pageKey_ * scoreViewW_ * 0.85f;
            ImGui::SetScrollX(std::clamp(x, 0.0f, ImGui::GetScrollMaxX()));
        } else {
            float y = pageKey_ == 2 ? ImGui::GetScrollMaxY() : pageKey_ == -2 ? 0 : ImGui::GetScrollY() + pageKey_ * scoreViewH_ * 0.85f;
            ImGui::SetScrollY(std::clamp(y, 0.0f, ImGui::GetScrollMaxY()));
        }
        pageKey_ = 0;
    }
    // Dragging a selection past the edge scrolls.
    if (dragging_ && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        ImVec2 m = ImGui::GetIO().MousePos, wp = ImGui::GetWindowPos();
        float edge = 30 * scale_, speed = 600 * scale_ * ImGui::GetIO().DeltaTime;
        if (m.y > wp.y + scoreViewH_ - edge) ImGui::SetScrollY(std::min(ImGui::GetScrollMaxY(), ImGui::GetScrollY() + speed));
        if (m.y < wp.y + edge) ImGui::SetScrollY(std::max(0.0f, ImGui::GetScrollY() - speed));
        if (m.x > wp.x + scoreViewW_ - edge) ImGui::SetScrollX(std::min(ImGui::GetScrollMaxX(), ImGui::GetScrollX() + speed));
        if (m.x < wp.x + edge) ImGui::SetScrollX(std::max(0.0f, ImGui::GetScrollX() - speed));
        lastUserScroll_ = now_;
    }
    // Ctrl+wheel zooms.
    if (ImGui::IsWindowHovered() && ImGui::GetIO().KeyCtrl && ImGui::GetIO().MouseWheel != 0) {
        state_.zoom = std::clamp(state_.zoom * (ImGui::GetIO().MouseWheel > 0 ? 1.1f : 1 / 1.1f), 0.5f, 2.5f);
        layoutDirty_ = true;
    }
    chromeShadow(dl, clipMin, ImVec2(scoreViewW_, scoreViewH_));
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

// caretPoint is where the edit caret is on the layout: its beat's x and its
// string's y (the system's top where the staff has no tab); −1s if it
// isn't on the page.
ImVec2 App::caretPoint() const {
    const BarBox* b = layout_.Box(caret_.bar);
    const int si = layout_.SystemOf(caret_.bar);
    if (!b || si < 0 || caret_.track < 0 || caret_.track >= int(score_.tracks.size())) return ImVec2(-1, -1);
    const Track& t = score_.tracks[size_t(caret_.track)];
    if (caret_.staff < 0 || caret_.staff >= int(t.staves.size())) return ImVec2(-1, -1);
    const Staff& st = t.staves[size_t(caret_.staff)];
    if (size_t(caret_.bar) >= st.bars.size()) return ImVec2(-1, -1);
    const Bar& bar = st.bars[size_t(caret_.bar)];
    if (caret_.voice < 0 || caret_.voice >= int(bar.voices.size())) return ImVec2(-1, -1);
    const auto& beats = bar.voices[size_t(caret_.voice)].beats;
    if (caret_.beat < 0 || caret_.beat >= int(beats.size())) return ImVec2(-1, -1);
    const int on = b->OnsetAt(beats[size_t(caret_.beat)].start);
    const System& sys = layout_.systems[size_t(si)];
    float y = sys.y;
    for (const Row& r : sys.rows)
        if (r.track == caret_.track && r.staff == caret_.staff && r.kind == RowKind::Tab) y = sys.y + r.y + r.top + r.gap * float(st.Strings() - caret_.string);
    return ImVec2(on >= 0 ? b->onsetX[size_t(on)] : b->notesX, y);
}

void App::scoreMouse(ImVec2 origin, bool hovered) {
    ImGuiIO& io = ImGui::GetIO();
    ImVec2 rel(io.MousePos.x - origin.x, io.MousePos.y - origin.y);
    auto onsetEnd = [&](const Hit& h) {
        const BarBox* b = layout_.Box(h.bar);
        const auto& mb = score_.masterBars[size_t(h.bar)];
        if (!b || h.onset < 0 || h.onset + 1 >= int(b->onsets.size())) return mb.start + mb.Duration();
        return mb.start + b->onsets[size_t(h.onset + 1)];
    };
    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        // Double-click selects the bar (Shift: from the selection to it).
        Hit h = HitTest(score_, layout_, rel);
        if (h.ok) {
            const auto& mb = score_.masterBars[size_t(h.bar)];
            int a = mb.start, b = mb.start + mb.Duration();
            if (io.KeyShift && vs_.hasSelection) a = std::min(a, vs_.selFrom), b = std::max(b, vs_.selTo);
            dragging_ = false;
            setSelection(a, b);
            if (!player_.Playing()) seekTick(a);
            return;
        }
    }
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        Hit h = HitTest(score_, layout_, rel);
        if (h.ok) {
            if (io.KeyShift && vs_.hasSelection) {
                int a = std::min(vs_.selFrom, h.tick);
                int b = std::max(vs_.selTo, onsetEnd(h));
                setSelection(a, b);
                return;
            }
            dragging_ = true;
            dragAnchor_ = h.tick;
            dragStart_ = io.MousePos;
            // The caret goes to the beat clicked, on its string.
            const Track& t = score_.tracks[size_t(h.track)];
            const Staff& st = t.staves[size_t(h.staff)];
            caret_.track = h.track;
            caret_.staff = h.staff;
            caret_.bar = h.bar;
            const Bar& bar = st.bars[size_t(h.bar)];
            int rel2 = h.tick - score_.masterBars[size_t(h.bar)].start;
            // The voice with a beat starting there, preferring the current one.
            int voice = std::clamp(caret_.voice, 0, int(bar.voices.size()) - 1);
            auto startsAt = [&](int v) {
                for (const auto& b : bar.voices[size_t(v)].beats)
                    if (b.grace == Grace::None && b.start == rel2 && !b.empty) return true;
                return false;
            };
            if (!startsAt(voice))
                for (int v = 0; v < int(bar.voices.size()); v++)
                    if (startsAt(v)) {
                        voice = v;
                        break;
                    }
            caret_.voice = voice;
            caret_.beat = std::max(0, BeatAt(bar.voices[size_t(voice)], rel2));
            if (h.string > 0) caret_.string = h.string;
            ClampCaret(score_, caret_);
            pendingDigit_ = -1;
        }
    }
    if (dragging_) {
        Hit h = HitTest(score_, layout_, rel);
        float moved = std::fabs(io.MousePos.x - dragStart_.x) + std::fabs(io.MousePos.y - dragStart_.y);
        if (h.ok && moved > 6 * scale_) {
            int a = std::min(dragAnchor_, h.tick);
            int b = std::max(dragAnchor_, h.tick);
            // The end takes in the beat it's on.
            Hit end = h.tick >= dragAnchor_ ? h : HitTest(score_, layout_, ImVec2(dragStart_.x - origin.x, dragStart_.y - origin.y));
            b = std::max(b, onsetEnd(end));
            vs_.hasSelection = true;
            vs_.selFrom = a;
            vs_.selTo = b;
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            dragging_ = false;
            if (moved <= 6 * scale_) {
                // A click: play from there, and drop the selection unless it's inside it.
                if (vs_.hasSelection && (dragAnchor_ < vs_.selFrom || dragAnchor_ >= vs_.selTo)) clearSelection();
                seekTick(dragAnchor_);
            } else {
                setSelection(vs_.selFrom, vs_.selTo);
                if (!player_.Playing()) seekTick(vs_.selFrom);
            }
        }
    }
}

// --- the mixer ---

void App::mixer(ImVec2 size) {
    const Palette& p = PaletteOf(state_.theme);
    const float k = scale_;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, U32(p.card));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14 * k, 12 * k));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6 * k, 6 * k));
    ImGui::BeginChild("mixer", size, ImGuiChildFlags_AlwaysUseWindowPadding);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 panel = ImGui::GetWindowPos();
    {
        // The panel stands a little proud of the score: its shadow falls
        // to the left, over the score's edge.
        ImU32 dark = IM_COL32(0, 0, 0, int(255 * ShadowOf(state_.theme) * 0.6f));
        dl->PushClipRectFullScreen();
        fx::HGradient(dl, ImVec2(panel.x - 14 * k, panel.y), ImVec2(panel.x, panel.y + size.y), dark & ~IM_COL32_A_MASK, dark);
        dl->PopClipRect();
        dl->AddLine(ImVec2(panel.x + 0.5f, panel.y), ImVec2(panel.x + 0.5f, panel.y + size.y), U32(p.border), 1);
    }
    ImGui::PushFont(bold_);
    ImGui::TextUnformatted("Mixer");
    ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextDisabled("  changes playback only");
    ImGui::Dummy(ImVec2(0, 2 * k));
    float master = state_.masterVolume;
    // Values beside the sliders, where the grab can't cover them.
    auto valueBeside = [&](const char* text) {
        ImGui::SameLine(0, 8 * k);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", text);
    };
    const float valueW = ImGui::CalcTextSize("R 100").x + 8 * k;
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Master");
    ImGui::SameLine(0, 10 * k);
    if (slider("##master", &master, 0, 1, ImGui::GetContentRegionAvail().x - valueW, U32(p.accent))) {
        state_.masterVolume = master;
        player_.SetMasterVolume(master);
    }
    char mv[16];
    std::snprintf(mv, sizeof mv, "%.0f%%", master * 100);
    valueBeside(mv);
    ImGui::Dummy(ImVec2(0, 2 * k));
    const bool rec = player_.HasRecording();
    bool anySolo = false;
    for (const auto& [t, m] : view_.mix) anySolo |= m.solo && ((t >= 0 && t < int(score_.tracks.size())) || (t == -1 && rec));
    // The recording first, if there is one (its mix is kept as track -1),
    // then the tracks.
    static const Track noTrack;
    for (int t = rec ? -1 : 0; t < int(score_.tracks.size()); t++) {
        const bool isRec = t < 0;
        const Track& tr = isRec ? noTrack : score_.tracks[size_t(t)];
        Mix& m = view_.mix[t];
        ImGui::PushID(t);
        // Its colour, lightened if it's too dark to show on a dark ground
        // (Guitar Pro's navy and maroon).
        ImVec4 tc = isRec ? p.accent : trackColour(tr);
        if (state_.theme != Theme::Light) {
            float luma = 0.3f * tc.x + 0.59f * tc.y + 0.11f * tc.z;
            if (luma < 0.42f) tc = mix4(tc, ImVec4(1, 1, 1, 1), std::min(0.6f, (0.42f - luma) * 1.6f));
        }
        // Silent just now (muted, or another track is soloed): drawn quieter.
        const bool silent = m.mute || (anySolo && !m.solo);
        const float live = ease(ImGui::GetID("##live"), silent ? 0.0f : 1.0f, 12);
        // Each track is a strip: a hairline above and a wash of its
        // colour that fades out to the right, drawn under the controls
        // once their height is known.
        const ImVec2 stripAt = ImGui::GetCursorScreenPos();
        const float cw = ImGui::GetContentRegionAvail().x;
        dl->ChannelsSplit(2);
        dl->ChannelsSetCurrent(1);
        ImGui::Dummy(ImVec2(0, 3 * k));
        ImVec2 c = ImGui::GetCursorScreenPos();
        if (state_.theme != Theme::Light && !silent) fx::Glow(dl, ImVec2(c.x + 5 * k, c.y + 9 * k), 12 * k, 12 * k, U32(tc, 0.35f));
        dl->AddCircleFilled(ImVec2(c.x + 5 * k, c.y + 9 * k), 4.5f * k, U32(tc, 0.45f + 0.55f * live), 16);
        ImGui::Dummy(ImVec2(14 * k, 18 * k));
        ImGui::SameLine();
        std::string name = isRec ? "Recording" : tr.name.empty() ? "Track " + std::to_string(t + 1) : tr.name;
        ImGui::PushFont(bold_);
        ImGui::TextColored(ImVec4(p.text.x, p.text.y, p.text.z, 0.55f + 0.45f * live), "%s", name.c_str());
        ImGui::PopFont();
        float right = ImGui::GetWindowContentRegionMax().x;
        ImGui::SameLine(right - 2 * (26 * k) - 4 * k);
        auto toggle = [&](const char* label, bool& v, ImVec4 on, const char* tip) {
            ImVec2 at = ImGui::GetCursorScreenPos(), sz(26 * k, 22 * k), b(at.x + sz.x, at.y + sz.y);
            bool clicked = ImGui::InvisibleButton(label, sz);
            ImGuiID item = ImGui::GetItemID();
            const float lit = ease(item, ImGui::IsItemHovered() ? 1.0f : 0.0f, 20), lamp = ease(item + 1, v ? 1.0f : 0.0f, 16);
            // Off: a quiet key. On: lit in its colour, with a glow.
            dl->AddRectFilled(at, b, fx::Blend(U32(p.frame), U32(p.hover), lit));
            if (lamp > 0) {
                if (state_.theme != Theme::Light) fx::Halo(dl, at, b, 7 * k, U32(on, 0.3f * lamp));
                fx::VGradient(dl, at, b, U32(mix4(on, ImVec4(1, 1, 1, 1), 0.2f), 0.95f * lamp), U32(on, 0.9f * lamp));
            }
            ImVec2 ts = ImGui::CalcTextSize(label);
            dl->AddText(ImVec2(std::round(at.x + (sz.x - ts.x) / 2), std::round(at.y + (sz.y - ts.y) / 2)),
                        fx::Blend(fx::Blend(U32(p.muted), U32(p.text), lit), IM_COL32_WHITE, lamp), label);
            tooltip(tip);
            if (clicked) v = !v;
            return clicked;
        };
        bool changed = toggle("M", m.mute, ImVec4(0.86f, 0.30f, 0.30f, 1), "Mute");
        ImGui::SameLine(0, 4 * k);
        changed |= toggle("S", m.solo, ImVec4(0.85f, 0.62f, 0.10f, 1), "Solo");
        ImGui::TextDisabled("%s", isRec ? "The song as recorded" : tr.Percussion() ? "Drums" : instrumentName(tr.program));
        float vol = m.volume * 100;
        float half = (ImGui::GetContentRegionAvail().x - 2 * valueW - 12 * k) / 2;
        if (isRec) half = half * 2 + valueW + 6 * k;  // no pan: its volume takes the row
        const ImU32 fill = fx::Blend(U32(p.muted), U32(tc), 0.25f + 0.75f * live);
        if (slider("##vol", &vol, 0, 150, half, fill)) {
            m.volume = vol / 100;
            changed = true;
        }
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) {
            m.volume = 1;
            changed = true;
        }
        tooltip("Volume. Double-click to reset.");
        char vt[16];
        std::snprintf(vt, sizeof vt, "%.0f%%", m.volume * 100);
        valueBeside(vt);
        if (isRec) {
            if (changed) player_.SetRecordingMix(m);
            ImGui::Dummy(ImVec2(0, 2 * k));
            ImVec2 a(stripAt.x - 14 * k, stripAt.y - 3 * k), b(stripAt.x + cw + 14 * k, ImGui::GetCursorScreenPos().y - 3 * k);
            dl->ChannelsSetCurrent(0);
            dl->AddLine(ImVec2(a.x, a.y + 0.5f), ImVec2(b.x, a.y + 0.5f), U32(p.border, 0.8f), 1);
            float wash = (state_.theme == Theme::Light ? 0.10f : 0.13f) * (0.3f + 0.7f * live);
            fx::HGradient(dl, ImVec2(a.x, a.y + 1), ImVec2(a.x + (b.x - a.x) * 0.8f, b.y), U32(tc, wash), U32(tc, 0));
            dl->ChannelsMerge();
            ImGui::PopID();
            continue;
        }
        ImGui::SameLine(0, 6 * k);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, valueW - ImGui::CalcTextSize(vt).x - 8 * k));
        float pan = m.pan < 0 ? tr.balance / 16.0f : m.pan;
        int panPct = int(std::lround((pan - 0.5f) * 200));
        char fmt[32];
        std::snprintf(fmt, sizeof fmt, panPct == 0 ? "C" : panPct < 0 ? "L %d" : "R %d", std::abs(panPct));
        // Pan: filled out from the centre, which has a notch.
        if (slider("##pan", &pan, 0, 1, half, fill, 0.5f)) {
            m.pan = pan;
            changed = true;
        }
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) {
            m.pan = -1;
            changed = true;
        }
        tooltip("Pan. Double-click to reset.");
        valueBeside(fmt);
        if (changed) player_.SetMix(t, m);
        ImGui::Dummy(ImVec2(0, 2 * k));
        {
            ImVec2 a(stripAt.x - 14 * k, stripAt.y - 3 * k), b(stripAt.x + cw + 14 * k, ImGui::GetCursorScreenPos().y - 3 * k);
            dl->ChannelsSetCurrent(0);
            dl->AddLine(ImVec2(a.x, a.y + 0.5f), ImVec2(b.x, a.y + 0.5f), U32(p.border, 0.8f), 1);
            float wash = (state_.theme == Theme::Light ? 0.10f : 0.13f) * (0.3f + 0.7f * live);
            fx::HGradient(dl, ImVec2(a.x, a.y + 1), ImVec2(a.x + (b.x - a.x) * 0.8f, b.y), U32(tc, wash), U32(tc, 0));
            dl->ChannelsMerge();
        }
        ImGui::PopID();
    }
    chromeShadow(dl, panel, size);
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}

// --- status bar ---

void App::goToBar() {
    if (goToRequested_) {
        ImGui::OpenPopup("Go to bar");
        goToRequested_ = false;
        int now = std::clamp(loaded_ && !seq_.plays.empty() ? seq_.plays[size_t(std::max(0, seq_.PlayAt(player_.Position())))].bar + 1 : 1, 1,
                                std::max(1, score_.Bars()));
        std::snprintf(goToText_, sizeof goToText_, "%d", now);
        goToFocus_ = true;
    }
    const float k = scale_;
    popupFade("Go to bar");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16 * k, 14 * k));
    const bool open = ImGui::BeginPopupModal("Go to bar", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar);
    if (open) {
        popupBegun("Go to bar");
        ImGui::TextDisabled("Go to bar (1\xE2\x80\x93%d)", score_.Bars());
        ImGui::SetNextItemWidth(160 * k);
        if (goToFocus_) {
            ImGui::SetKeyboardFocusHere();
            goToFocus_ = false;
        }
        bool enter = ImGui::InputText("##bar", goToText_, sizeof goToText_,
                                      ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        if (enter && loaded_ && goToText_[0]) {
            int bar = std::clamp(std::atoi(goToText_), 1, score_.Bars()) - 1;
            seekTick(score_.masterBars[size_t(bar)].start);
            ensureVisible(bar, true);
            lastUserScroll_ = -10;
            ImGui::CloseCurrentPopup();
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
    if (open) ImGui::PopStyleVar();
    else popupClosed("Go to bar");
}

void App::overview() {
    const Palette& p = PaletteOf(state_.theme);
    const float k = scale_, h = 30 * k;
    ImVec2 o = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(o, ImVec2(o.x + w, o.y + h), U32(p.bg));
    const int bars = score_.Bars();
    const float x0 = o.x + 12 * k, x1 = o.x + w - 12 * k, bw = (x1 - x0) / float(bars);
    const float top = std::round(o.y + 3 * k), bottom = std::round(o.y + h - 4 * k);
    auto xOf = [&](double bar) { return x0 + float(bar) * bw; };
    const bool light = state_.theme == Theme::Light;

    // The strip is sunk into the bar, as the position display is.
    {
        ImU32 well = state_.theme == Theme::Oled ? U32(p.card) : fx::Blend(U32(p.bg), IM_COL32(0, 0, 0, 255), light ? 0.045f : 0.32f);
        dl->AddRectFilled(ImVec2(x0, top), ImVec2(x1, bottom), well);
        fx::VGradient(dl, ImVec2(x0, top), ImVec2(x1, top + 5 * k), IM_COL32(0, 0, 0, light ? 12 : 56), IM_COL32(0, 0, 0, 0));
    }

    // Sections: alternate bands, a tick and the name where each starts.
    std::vector<int> starts;
    for (int b = 0; b < bars; b++)
        if (score_.masterBars[size_t(b)].hasSection) starts.push_back(b);
    for (size_t i = 0; i < starts.size(); i++) {
        int a = starts[i], z = i + 1 < starts.size() ? starts[i + 1] : bars;
        if (i % 2 == 1) dl->AddRectFilled(ImVec2(xOf(a), top), ImVec2(xOf(z), bottom), U32(p.frame, light ? 0.9f : 0.75f));
    }

    // Where playing is, in bars (and parts of one), or −1.
    double playBar = -1;
    if (vs_.cursorTick >= 0) {
        int b = barOfTick(int(vs_.cursorTick));
        const auto& mb = score_.masterBars[size_t(b)];
        playBar = b + (vs_.cursorTick - mb.start) / std::max(1, mb.Duration());
    }

    // How busy each bar is in the shown track (on the highway, the one it
    // shows): a quiet sketch of the song, the part already played in the
    // accent colour.
    int shown = view_.tracks.empty() ? 0 : view_.tracks[0].track;
    if (view_.highway && highwayTrack() >= 0) shown = highwayTrack();
    const Track& t = score_.tracks[size_t(shown)];
    std::vector<float> busy(size_t(bars), 0);
    float most = 1e-6f;
    for (int b = 0; b < bars && b < int(t.Main().bars.size()); b++) {
        int notes = 0;
        for (const auto& v : t.Main().bars[size_t(b)].voices)
            for (const auto& bt : v.beats) notes += bt.IsRest() ? 0 : 1;
        busy[size_t(b)] = float(notes) / std::max(1.0f, float(score_.masterBars[size_t(b)].Duration()) / kTicksPerQuarter);
        most = std::max(most, busy[size_t(b)]);
    }
    const float barTop = top + 13 * k;
    const ImU32 quiet = U32(p.muted, light ? 0.5f : 0.42f), played = fx::Blend(U32(p.muted, 0.9f), U32(p.accent, 0.9f), 0.72f);
    for (int b = 0; b < bars; b++) {
        if (busy[size_t(b)] <= 0) continue;
        float f = std::sqrt(busy[size_t(b)] / most);
        float y = std::round(bottom - (bottom - barTop) * std::max(0.12f, f));
        float l = xOf(b) + (bw > 3 * k ? 0.5f * k : 0), r = xOf(b + 1) - (bw > 3 * k ? 0.5f * k : 0);
        // The bar being played fills with the accent as it goes.
        float done = playBar < 0 ? 0 : float(std::clamp(playBar - b, 0.0, 1.0));
        float mid = l + (r - l) * done;
        if (done > 0) fx::VGradient(dl, ImVec2(l, y), ImVec2(mid, bottom), played, fx::Fade(played, 0.6f));
        if (done < 1) fx::VGradient(dl, ImVec2(mid, y), ImVec2(r, bottom), quiet, fx::Fade(quiet, 0.6f));
    }

    // The selection, what's on screen, and what's playing.
    if (vs_.hasSelection) {
        double a = barOfTick(vs_.selFrom), z = barOfTick(std::max(vs_.selFrom, vs_.selTo - 1)) + 1;
        dl->AddRectFilled(ImVec2(xOf(a), top), ImVec2(xOf(z), bottom), U32(p.accent, 0.22f));
        dl->AddRectFilled(ImVec2(std::round(xOf(a)), top), ImVec2(std::round(xOf(a)) + 1, bottom), U32(p.accent, 0.8f));
        dl->AddRectFilled(ImVec2(std::round(xOf(z)) - 1, top), ImVec2(std::round(xOf(z)), bottom), U32(p.accent, 0.8f));
    }
    {
        int first = -1, last = -1;
        if (view_.highway && hwFirstBar_ >= 0) {
            first = std::min(hwFirstBar_, hwLastBar_);
            last = std::max(hwFirstBar_, hwLastBar_);
        } else if (!view_.highway && !layout_.systems.empty()) {
            float hh = headerHeight();
            for (const auto& sys : layout_.systems) {
                for (const auto& bb : sys.bars) {
                    bool on = view_.horizontal ? bb.x + bb.w > scoreScrollX_ && bb.x < scoreScrollX_ + scoreViewW_
                                               : hh + sys.y + sys.height > scoreScrollY_ && hh + sys.y < scoreScrollY_ + scoreViewH_;
                    if (!on) continue;
                    if (first < 0) first = bb.bar;
                    last = bb.bar;
                }
            }
        }
        if (first >= 0) {
            // What's on screen: lifted a little, with a fine frame.
            ImVec2 a(std::round(xOf(first)), top), b(std::round(xOf(last + 1)), bottom);
            dl->AddRectFilled(a, b, U32(p.text, light ? 0.05f : 0.07f));
            dl->AddRect(a, b, U32(p.text, light ? 0.5f : 0.42f), 0, 0, 1);
        }
    }
    ImFont* f = ui_;
    const float fs = 12 * k;
    for (size_t i = 0; i < starts.size(); i++) {
        int a = starts[i], z = i + 1 < starts.size() ? starts[i + 1] : bars;
        const auto& mb = score_.masterBars[size_t(a)];
        std::string name = mb.section.empty() ? mb.sectionLetter : mb.section;
        float sx = std::round(xOf(a));
        if (a > 0) dl->AddRectFilled(ImVec2(sx, top), ImVec2(sx + 1, bottom), U32(p.muted, 0.7f));
        float room = xOf(z) - xOf(a) - 5 * k;
        if (room < 14 * k || name.empty()) continue;
        ImVec4 clip(xOf(a) + 3 * k, top, xOf(a) + 3 * k + room, bottom);
        // The section being played is named in the accent colour.
        bool here = playBar >= a && playBar < z;
        dl->AddText(f, fs, ImVec2(sx + 5 * k, top + 1 * k), here ? U32(p.accent) : U32(p.text, 0.78f), name.c_str(), nullptr, 0, &clip);
    }
    if (playBar >= 0) {
        // The playhead: a fine line with a soft light round it and a
        // marker on top.
        float x = std::round(xOf(playBar));
        if (!light) fx::GlowV(dl, x, top, bottom, 7 * k, U32(p.accent, 0.4f));
        dl->AddRectFilled(ImVec2(x - 1, top - 1 * k), ImVec2(x + 1, bottom + 1 * k), U32(p.accent));
        dl->AddTriangleFilled(ImVec2(x - 4 * k, top - 2 * k), ImVec2(x + 4 * k, top - 2 * k), ImVec2(x, top + 3 * k), U32(p.accent));
    }

    // A click or drag jumps there; hovering names the bar and its section.
    ImGui::SetCursorScreenPos(o);
    ImGui::InvisibleButton("##overview", ImVec2(w, h));
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) {
        float mx = ImGui::GetIO().MousePos.x;
        int bar = std::clamp(int((mx - x0) / bw), 0, bars - 1);
        if (ImGui::IsItemActive() && (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::GetIO().MouseDelta.x != 0)) {
            if (bar != overviewBar_ || ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                overviewBar_ = bar;
                seekTick(score_.masterBars[size_t(bar)].start);
                ensureVisible(bar, true);
                followSystem_ = -1;
            }
        }
        std::string sec;
        for (int a : starts)
            if (a <= bar) {
                const auto& mb = score_.masterBars[size_t(a)];
                sec = mb.section.empty() ? mb.sectionLetter : mb.section;
            }
        // The bar under the pointer lights up.
        dl->AddRectFilled(ImVec2(xOf(bar), top), ImVec2(std::max(xOf(bar) + 1, xOf(bar + 1)), bottom), U32(p.text, light ? 0.12f : 0.16f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(9 * k, 6 * k));
        if (ImGui::BeginTooltip()) {
            popupBegun();
            ImGui::Text("Bar %d%s%s", bar + 1, sec.empty() ? "" : "  \xC2\xB7  ", sec.c_str());
            ImGui::EndTooltip();
        }
        ImGui::PopStyleVar();
    }
    if (!ImGui::IsItemActive()) overviewBar_ = -1;
    dl->AddLine(ImVec2(o.x, o.y + h - 1), ImVec2(o.x + w, o.y + h - 1), U32(p.border), 1);
}

void App::statusBar() {
    const Palette& p = PaletteOf(state_.theme);
    const float k = scale_, h = kStatusH * k;
    ImVec2 o = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(o, ImVec2(o.x + w, o.y + h), U32(p.bg));
    dl->AddLine(o, ImVec2(o.x + w, o.y), U32(p.border), 1);
    float ty = o.y + (h - ImGui::GetFontSize()) / 2;
    float x = o.x + 12 * k;
    auto put = [&](const std::string& s, ImU32 col) {
        dl->AddText(ImVec2(x, ty), col, s.c_str());
        x += ImGui::CalcTextSize(s.c_str()).x + 18 * k;
    };
    if (loaded_) {
        if (editMode_) {
            const Track& t = score_.tracks[size_t(caret_.track)];
            const Staff& st = t.staves[size_t(caret_.staff)];
            {
                // The mode, as a small lit tag.
                ImVec2 ts = ImGui::CalcTextSize("EDITING");
                ImVec2 a(std::round(x - 2 * k), std::round(o.y + 4 * k)), b(std::round(x + ts.x + 12 * k), std::round(o.y + h - 3 * k));
                fx::VGradient(dl, a, b, fx::Blend(U32(p.accent), IM_COL32_WHITE, 0.16f), fx::Blend(U32(p.accent), IM_COL32_BLACK, 0.06f));
                dl->AddText(ImVec2(a.x + 7 * k, ty), U32(p.accentText), "EDITING");
                x = b.x + 14 * k;
            }
            std::string where = (t.name.empty() ? "Track " + std::to_string(caret_.track + 1) : t.name) + "  \xC2\xB7  Bar " +
                                std::to_string(caret_.bar + 1) + "  \xC2\xB7  Beat " + std::to_string(caret_.beat + 1);
            if (caret_.voice > 0) where += "  \xC2\xB7  Voice " + std::to_string(caret_.voice + 1);
            if (Editable(st)) where += "  \xC2\xB7  String " + std::to_string(st.Strings() - caret_.string + 1);
            else where += "  \xC2\xB7  not editable here";
            put(where, U32(p.text));
        } else {
            const auto& mb = score_.masterBars[size_t(std::clamp(barOfTick(std::max(0, int(vs_.cursorTick))), 0, score_.Bars() - 1))];
            char buf[64];
            double bpm = score_.tempo;
            // The tempo as written: a recording's beat-by-beat wavering
            // isn't.
            for (int b = 0; b <= mb.index; b++)
                for (const auto& tc : score_.masterBars[size_t(b)].tempos)
                    if (!tc.hidden) bpm = tc.shown > 0 ? tc.shown : tc.bpm;
            std::snprintf(buf, sizeof buf, "%d/%d   \xE2\x99\xA9 = %g", mb.numerator, mb.denominator, std::round(bpm * speed_));
            put(buf, U32(p.muted));
        }
        if (vs_.hasSelection) {
            int a = barOfTick(vs_.selFrom) + 1, b = barOfTick(vs_.selTo - 1) + 1;
            put(a == b ? "Selected: bar " + std::to_string(a) : "Selected: bars " + std::to_string(a) + "\xE2\x80\x93" + std::to_string(b), U32(p.accent));
        }
        int bad = 0;
        for (bool b : vs_.badBars) bad += b;
        if (bad) put(std::to_string(bad) + (bad == 1 ? " bar doesn't" : " bars don't") + " add up", U32(p.warn));
    }
    // Zoom on the right.
    char z[32];
    std::snprintf(z, sizeof z, "%d%%", int(std::lround(state_.zoom * 100)));
    ImVec2 zs = ImGui::CalcTextSize(z);
    dl->AddText(ImVec2(o.x + w - zs.x - 14 * k, ty), U32(p.muted), z);
    ImGui::Dummy(ImVec2(w, h));
}

// --- dialogs ---

void App::openDialog() {
    const Palette& p = PaletteOf(state_.theme);
    const float k = scale_;
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImVec2 size(std::min(660 * k, vp->Size.x - 40 * k), std::min(580 * k, vp->Size.y - 80 * k));
    popupFade("Open a tab");
    // It settles into place as it fades in.
    const float in = eased_[ImHashStr("Open a tab")];
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x / 2, vp->Pos.y + (70 - 10 * (1 - in)) * k), ImGuiCond_Always, ImVec2(0.5f, 0));
    ImGui::SetNextWindowSize(size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14 * k, 14 * k));
    if (!ImGui::BeginPopupModal("Open a tab", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
        ImGui::PopStyleVar();
        popupClosed("Open a tab");
        return;
    }
    ImGui::PopStyleVar();
    popupBegun("Open a tab");
    const float fade = ImGui::GetStyle().Alpha;
    ImDrawList* wdl = ImGui::GetWindowDrawList();
    // The search box: a magnifying glass, then what's typed, in one frame
    // with the accent round it.
    {
        ImVec2 at = ImGui::GetCursorScreenPos();
        const float bw = ImGui::GetContentRegionAvail().x, bh = ImGui::GetFontSize() + 20 * k;
        ImVec2 a(std::round(at.x), std::round(at.y)), b(std::round(at.x + bw), std::round(at.y + bh));
        if (state_.theme != Theme::Light) fx::Halo(wdl, a, b, 7 * k, U32(p.accent, 0.16f * fade));
        wdl->AddRectFilled(a, b, U32(p.frame, fade));
        wdl->AddRect(a, b, U32(p.accent, 0.7f * fade), 0, 0, 1);
        drawIcon(wdl, Icon::Search, ImVec2(std::round(a.x + 20 * k), std::round(a.y + bh / 2)), 7.5f * k, U32(p.muted, fade));
        ImGui::SetCursorScreenPos(ImVec2(a.x + 30 * k, a.y));
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        char buf[256];
        std::snprintf(buf, sizeof buf, "%s", query_.c_str());
        ImGui::SetNextItemWidth(bw - 34 * k);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8 * k, 10 * k));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
        if (ImGui::InputTextWithHint("##q", "Search your tabs: artist, song\xE2\x80\xA6", buf, sizeof buf)) {
            query_ = buf;
            openSel_ = 0;
        }
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        ImGui::SetCursorScreenPos(ImVec2(at.x, b.y));
        ImGui::Dummy(ImVec2(0, 0));
    }
    // What to list: matches, best first; or recent files then everything.
    std::vector<const TabFile*> list;
    std::vector<TabFile> recent;
    if (query_.empty()) {
        for (const auto& r : state_.recent) {
            if (!fs::exists(fs::u8path(r))) continue;
            TabFile f;
            f.path = r;
            f.name = u8(fs::u8path(r).stem());
            f.folder = "Recent";
            recent.push_back(f);
        }
        for (const auto& f : recent) list.push_back(&f);
        for (const auto& f : files_) list.push_back(&f);
    } else {
        for (const auto& f : files_)
            if (Matches(f, query_)) list.push_back(&f);
        std::stable_sort(list.begin(), list.end(), [&](const TabFile* a, const TabFile* b) { return MatchScore(*a, query_) < MatchScore(*b, query_); });
    }
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) openSel_ = std::min(openSel_ + 1, int(list.size()) - 1);
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) openSel_ = std::max(openSel_ - 1, 0);
    if (ImGui::IsKeyPressed(ImGuiKey_PageDown)) openSel_ = std::min(openSel_ + 10, int(list.size()) - 1);
    if (ImGui::IsKeyPressed(ImGuiKey_PageUp)) openSel_ = std::max(openSel_ - 10, 0);
    std::string chosen;
    if ((ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)) && openSel_ >= 0 && openSel_ < int(list.size()))
        chosen = list[size_t(openSel_)]->path;
    ImGui::Dummy(ImVec2(0, 4 * k));
    const float footH = ImGui::GetFrameHeightWithSpacing() + 8 * k;
    float listH = ImGui::GetContentRegionAvail().y - footH;
    ImGui::BeginChild("files", ImVec2(0, listH));
    if (!scanned_) ImGui::TextDisabled("Looking for tabs\xE2\x80\xA6");
    else if (list.empty()) ImGui::TextDisabled(query_.empty() ? "No tabs found in your Documents\\guitar or Downloads folders." : "Nothing matches.");
    const float rowH = 32 * k;
    ImGuiListClipper clip;
    clip.Begin(int(list.size()), rowH + ImGui::GetStyle().ItemSpacing.y);
    while (clip.Step()) {
        for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) {
            const TabFile& f = *list[size_t(i)];
            ImGui::PushID(i);
            ImVec2 at = ImGui::GetCursorScreenPos();
            const float rw = ImGui::GetContentRegionAvail().x;
            bool sel = i == openSel_;
            if (ImGui::InvisibleButton("##f", ImVec2(rw, rowH))) openSel_ = i;
            bool hov = ImGui::IsItemHovered();
            if (hov && ImGui::IsMouseDoubleClicked(0)) chosen = f.path;
            if (sel && (ImGui::IsKeyPressed(ImGuiKey_DownArrow) || ImGui::IsKeyPressed(ImGuiKey_UpArrow) ||
                        ImGui::IsKeyPressed(ImGuiKey_PageDown) || ImGui::IsKeyPressed(ImGuiKey_PageUp)))
                ImGui::SetScrollHereY();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImVec2 b(at.x + rw, at.y + rowH);
            // The one chosen has a wash of the accent, strongest at the
            // left; the one under the pointer a plain lift.
            const float lit = ease(ImGui::GetItemID(), hov ? 1.0f : 0.0f, 24);
            if (sel) fx::HGradient(dl, at, b, U32(p.accent, 0.30f * fade), U32(p.accent, 0.07f * fade));
            else if (lit > 0) dl->AddRectFilled(at, b, U32(p.hover, 0.7f * lit * fade));
            const float ty = std::round(at.y + (rowH - ImGui::GetFontSize()) / 2);
            // The kind of file, as a small tag at the right; its folder before it.
            std::string ext = lowerExt(f.path).substr(1);
            for (char& ch : ext) ch = char(std::toupper(static_cast<unsigned char>(ch)));
            const float tagW = ImGui::CalcTextSize("GPX").x + 12 * k, tagX = std::round(b.x - tagW - 10 * k);
            ImVec2 ta(tagX, std::round(at.y + (rowH - ImGui::GetFontSize() - 4 * k) / 2)), tb(tagX + tagW, ta.y + ImGui::GetFontSize() + 4 * k);
            dl->AddRect(ta, tb, sel ? U32(p.accent, 0.7f * fade) : fx::Blend(U32(p.border, fade), U32(p.muted, fade), 0.35f * lit), 0, 0, 1);
            ImVec2 es = ImGui::CalcTextSize(ext.c_str());
            dl->AddText(ui_, 12 * k, ImVec2(std::round(tagX + (tagW - es.x * 12 / 15) / 2), std::round(ta.y + (tb.y - ta.y - 12 * k) / 2 - 1)), U32(sel ? p.text : p.muted, fade), ext.c_str());
            ImVec2 fsz = ImGui::CalcTextSize(f.folder.c_str());
            dl->AddText(ImVec2(tagX - fsz.x - 12 * k, ty), U32(f.folder == "Recent" ? p.accent : p.muted, (f.folder == "Recent" ? 0.85f : 0.9f) * fade), f.folder.c_str());
            ImVec4 clipName(at.x, at.y, tagX - fsz.x - 24 * k, b.y);
            dl->AddText(nullptr, 0, ImVec2(at.x + 12 * k, ty), U32(p.text, (sel || hov ? 1.0f : 0.9f) * fade), f.name.c_str(), nullptr, 0, &clipName);
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    // The foot: a hairline, then browse, the count, the keys and cancel.
    {
        ImVec2 at = ImGui::GetCursorScreenPos();
        wdl->AddLine(ImVec2(at.x - 14 * k, at.y + 3 * k), ImVec2(at.x + ImGui::GetContentRegionAvail().x + 14 * k, at.y + 3 * k), U32(p.border, fade), 1);
        ImGui::Dummy(ImVec2(0, 8 * k - ImGui::GetStyle().ItemSpacing.y));
    }
    if (ImGui::Button("Browse\xE2\x80\xA6")) {
        std::string path;
        if (plat_->PickFile(path)) chosen = path;
    }
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%d tabs", int(files_.size()));
    {
        // What the keys do, if there's room for it.
        const float right = ImGui::GetWindowContentRegionMax().x - 80 * k - 16 * k;
        struct Hint {
            const char* keys;
            const char* what;
        };
        static const Hint hints[] = {{"\xE2\x86\x91 \xE2\x86\x93", "move"}, {"Enter", "open"}};
        float need = 0;
        for (const Hint& h : hints) need += keycaps(wdl, ImVec2(0, 0), h.keys, true) + 6 * k + ImGui::CalcTextSize(h.what).x + 14 * k;
        ImGui::SameLine();
        if (ImGui::GetCursorPosX() + 20 * k + need < right) {
            ImVec2 base = ImGui::GetWindowPos();
            float x = base.x + right - need + 14 * k, y = ImGui::GetCursorScreenPos().y + (ImGui::GetFrameHeight() - ImGui::GetFontSize() - 6 * k) / 2;
            for (const Hint& h : hints) {
                x += keycaps(wdl, ImVec2(x, y), h.keys) + 6 * k;
                wdl->AddText(ImVec2(x, y + 3 * k), U32(p.muted, fade), h.what);
                x += ImGui::CalcTextSize(h.what).x + 14 * k;
            }
        }
    }
    ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - 80 * k);
    bool close = ImGui::Button("Cancel", ImVec2(80 * k, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape);
    if (!chosen.empty()) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        ImGui::PopStyleVar();
        Open(chosen);
        return;
    }
    if (close) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}

void App::savePrompt() {
    const float k = scale_;
    ImGuiViewport* vp = ImGui::GetMainViewport();
    popupFade("Save changes?");
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x / 2, vp->Pos.y + vp->Size.y / 2), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20 * k, 18 * k));
    if (!ImGui::BeginPopupModal("Save changes?", nullptr,
                                ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::PopStyleVar();
        popupClosed("Save changes?");
        return;
    }
    ImGui::PopStyleVar();
    popupBegun("Save changes?");
    const Palette& pal = PaletteOf(state_.theme);
    ImGui::PushFont(bold_);
    ImGui::TextColored(pal.accent, "Save changes?");
    ImGui::PopFont();
    ImGui::TextUnformatted("This tab has changes that aren't saved.");
    ImGui::TextDisabled("They'd be saved to %s", u8(fs::u8path(savePath()).filename()).c_str());
    ImGui::Dummy(ImVec2(0, 4 * k));
    auto proceed = [&] {
        After a = after_;
        after_ = After::Nothing;
        if (a == After::Quit) {
            SaveSettings();
            plat_->Quit();
        } else if (a == After::Open) {
            savedVersion_ = hist_.Version();  // let Open go ahead
            Open(afterPath_);
        }
    };
    ImGui::PushStyleColor(ImGuiCol_Button, U32(pal.accent, 0.85f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, U32(pal.accent));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, U32(pal.accent));
    ImGui::PushStyleColor(ImGuiCol_Text, pal.accentText);
    bool saveClicked = ImGui::Button("Save", ImVec2(110 * k, 0)) || ImGui::IsKeyPressed(ImGuiKey_Enter);
    ImGui::PopStyleColor(4);
    if (saveClicked) {
        ImGui::CloseCurrentPopup();
        if (save()) proceed();
    }
    ImGui::SameLine();
    if (ImGui::Button("Don't save", ImVec2(110 * k, 0))) {
        ImGui::CloseCurrentPopup();
        savedVersion_ = hist_.Version();
        proceed();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(110 * k, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        after_ = After::Nothing;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}

void App::helpSheet() {
    const float k = scale_;
    ImGuiViewport* vp = ImGui::GetMainViewport();
    popupFade("Keyboard");
    const float in = eased_[ImHashStr("Keyboard")];
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x / 2, vp->Pos.y + vp->Size.y / 2 - 10 * (1 - in) * k), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24 * k, 20 * k));
    if (!ImGui::BeginPopupModal("Keyboard", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::PopStyleVar();
        popupClosed("Keyboard");
        return;
    }
    ImGui::PopStyleVar();
    popupBegun("Keyboard");
    const Palette& p = PaletteOf(state_.theme);
    const float fade = ImGui::GetStyle().Alpha;
    ImGui::PushFont(title_);
    ImGui::TextUnformatted("Keyboard");
    ImGui::PopFont();
    // Which Shredline this is, quietly at the top right.
    {
        const char* ver = "Shredline " SHREDLINE_VERSION;
        const float vw = ImGui::CalcTextSize(ver).x;
        ImGui::SameLine(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - vw));
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(ImVec4(p.muted.x, p.muted.y, p.muted.z, 0.9f), "%s", ver);
    }
    ImGui::Dummy(ImVec2(0, 4 * k));
    using Rows = std::initializer_list<std::pair<const char*, const char*>>;
    // Two columns of sections, each a key and what it does: one table, so
    // nothing stretches the window or clips a column. The keys are drawn
    // as caps.
    const float capH = ImGui::GetFontSize() + 6 * k, rowH = capH + 5 * k;
    auto column = [&](std::initializer_list<std::pair<const char*, Rows>> sections) {
        for (const auto& [title, rows] : sections) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::PushFont(bold_);
            ImGui::TextColored(p.accent, "%s", title);
            ImGui::PopFont();
            ImGui::Dummy(ImVec2(1, 5 * k));
            for (const auto& [key, what] : rows) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImVec2 at = ImGui::GetCursorScreenPos();
                float w = keycaps(ImGui::GetWindowDrawList(), at, key);
                ImGui::Dummy(ImVec2(w + 10 * k, rowH));
                ImGui::TableNextColumn();
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 3 * k);
                ImGui::TextColored(ImVec4(p.text.x, p.text.y, p.text.z, 0.8f), "%s", what);
            }
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Dummy(ImVec2(1, 8 * k));
        }
    };
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8 * k, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(4 * k, 0));
    const ImGuiTableFlags flags = ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX;
    ImVec2 colTop = ImGui::GetCursorScreenPos();
    if (ImGui::BeginTable("keysL", 2, flags)) {
        column({{"Playing", {{"Space", "play / pause"},
                             {"Home", "back to the start (of the selection)"},
                             {"Click", "play from there"},
                             {"Drag, Shift+click", "select bars and beats to loop"},
                             {"Double-click", "select the bar"},
                             {"Ctrl+L, F9", "loop on / off"},
                             {"Esc", "drop the selection"},
                             {"M, C", "metronome, count in"},
                             {"\xE2\x86\x90 \xE2\x86\x92", "a bar back / on"},
                             {"Alt+\xE2\x86\x90 \xE2\x86\x92", "move the loop back / on by its length"},
                             {"[ ]", "slower / faster (5%)"},
                             {"Ctrl+G", "go to a bar"}}},
                {"View", {{"Tab, Shift+Tab", "next / previous track"},
                          {"F3", "all tracks / one track"},
                          {"V", "pages / one long line"},
                          {"H", "highway: notes coming down the strings"},
                          {"Shift+H", "highway: lanes / fretboard / scroll"}, {"N", "highway: note names / frets"},
                          {"PgUp, PgDn, End", "scroll a screen, to the end"},
                          {"Ctrl+wheel, Ctrl+= / -", "zoom (Ctrl+0: 100%)"},
                          {"Ctrl+T", "theme: dark, OLED, light"},
                          {"Ctrl+O", "open a tab"}}}});
        ImGui::EndTable();
    }
    ImVec2 leftEnd = ImGui::GetItemRectMax();
    ImGui::SameLine(0, 44 * k);
    // A hairline between the columns.
    ImGui::GetWindowDrawList()->AddLine(ImVec2(std::round(leftEnd.x + 22 * k) + 0.5f, colTop.y), ImVec2(std::round(leftEnd.x + 22 * k) + 0.5f, leftEnd.y - 8 * k), U32(p.border, fade), 1);
    if (ImGui::BeginTable("keysR", 2, flags)) {
        column({{"Editing (E to start and stop)",
                 {{"\xE2\x86\x90 \xE2\x86\x92, Ctrl+\xE2\x86\x90 \xE2\x86\x92", "beat, bar"},
                  {"\xE2\x86\x91 \xE2\x86\x93, PgUp PgDn", "string, staff"},
                  {"0\xE2\x80\x93" "9", "fret (two digits quickly for 10+)"},
                  {"Alt+\xE2\x86\x91 \xE2\x86\x93", "move the note a string, same pitch"},
                  {"Del, R", "delete the note, make the beat a rest"},
                  {"+ / -", "shorter / longer"},
                  {". / /", "dotted / triplet"},
                  {"Ins, Shift+Del", "insert a rest / delete the beat"},
                  {"H S B V", "hammer-on, slide, bend, vibrato"},
                  {"P X O I", "palm mute, dead, ghost, let ring"},
                  {"L ;", "tie, accent"},
                  {"Ctrl+Z, Ctrl+Y", "undo, redo"},
                  {"Ctrl+S", "save as .gp"}}}});
        ImGui::EndTable();
    }
    ImGui::PopStyleVar(2);
    if ((ImGui::Button("Close", ImVec2(100 * k, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsKeyPressed(ImGuiKey_F1)) &&
        ImGui::GetFrameCount() != helpOpenedFrame_)
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    ImGui::PopStyleVar();
}

void App::toast() {
    double age = now_ - toastAt_;
    if (toast_.empty() || age > 4.5) return;
    const Palette& p = PaletteOf(state_.theme);
    const float k = scale_;
    // It rises into place and fades in, and fades out at the end.
    const float in = fx::EaseOut(float(age / 0.22));
    float alpha = float(std::min(1.0, (4.5 - age) / 0.4)) * in;
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImVec2 ts = ImGui::CalcTextSize(toast_.c_str());
    const float iconW = 26 * k;
    ImVec2 size(ts.x + iconW + 34 * k, ts.y + 20 * k);
    ImVec2 at(std::round(vp->Pos.x + (vp->Size.x - size.x) / 2), std::round(vp->Pos.y + vp->Size.y - size.y - (kStatusH + 22) * k + (1 - in) * 14 * k));
    ImVec2 b(at.x + size.x, at.y + size.y);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec4 tone = toastError_ ? p.warn : p.accent;
    fx::Shadow(dl, at, b, 24 * k, ShadowOf(state_.theme) * alpha);
    dl->AddRectFilled(at, b, U32(p.card, alpha));
    // A wash of its colour from the left, where its sign is.
    fx::HGradient(dl, at, ImVec2(at.x + size.x * 0.6f, b.y), U32(tone, 0.16f * alpha), U32(tone, 0));
    dl->AddRect(at, b, fx::Blend(U32(p.border, alpha), U32(tone, alpha), toastError_ ? 0.7f : 0.35f), 0, 0, 1);
    ImVec2 ic(std::round(at.x + 22 * k), std::round(at.y + size.y / 2));
    dl->AddCircleFilled(ic, 9 * k, U32(tone, 0.22f * alpha), 20);
    drawIcon(dl, toastError_ ? Icon::Warn : Icon::Tick, ic, 6 * k, U32(tone, alpha));
    dl->AddText(ImVec2(at.x + 18 * k + iconW, at.y + 10 * k), U32(p.text, alpha), toast_.c_str());
}

// --- keys ---

void App::keys() {
    ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput) return;
    if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
        // Esc closes a dropdown (modal dialogs see to their own).
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::ClosePopupsExceptModals();
        return;
    }
    auto pressed = [](ImGuiKey key, bool repeat = false) { return ImGui::IsKeyPressed(key, repeat); };
    const bool ctrl = io.KeyCtrl, shift = io.KeyShift, alt = io.KeyAlt;
    if (ctrl && pressed(ImGuiKey_O)) openRequested_ = true;
    if (ctrl && pressed(ImGuiKey_T)) state_.theme = NextTheme(state_.theme);
    if (pressed(ImGuiKey_F1)) helpRequested_ = true;
    if (loaded_ && pressed(ImGuiKey_F3)) toggleMultitrack();
    if (loaded_ && !editMode_) {
        if (pressed(ImGuiKey_PageDown, true)) pageKey_ = 1;
        if (pressed(ImGuiKey_PageUp, true)) pageKey_ = -1;
        if (pressed(ImGuiKey_End)) pageKey_ = 2;
        if (ctrl && pressed(ImGuiKey_Home)) pageKey_ = -2;
    }
    if (loaded_ && pressed(ImGuiKey_F9)) {
        loop_ = !loop_;
        applyRange();
    }
    if (loaded_ && view_.highway && !ctrl && !alt && pressed(ImGuiKey_N)) state_.highwayNotes = !state_.highwayNotes;
    if (loaded_ && !ctrl && !alt && pressed(ImGuiKey_Tab)) {
        int n = int(score_.tracks.size());
        if (view_.highway) {
            // On the highway: the next track it can show.
            auto st = highwayTracks();
            auto it = std::find(st.begin(), st.end(), highwayTrack());
            if (it != st.end() && st.size() > 1) {
                int i = int(it - st.begin()), m = int(st.size());
                view_.highwayTrack = st[size_t((i + (shift ? m - 1 : 1)) % m)];
                message(score_.tracks[size_t(view_.highwayTrack)].name);
            }
        } else if (view_.tracks.size() == 1) {
            showOnly((view_.tracks[0].track + (shift ? n - 1 : 1)) % n);
        }
    }
    if (ctrl && (pressed(ImGuiKey_Equal, true) || pressed(ImGuiKey_KeypadAdd, true))) {
        state_.zoom = std::min(2.5f, state_.zoom * 1.1f);
        layoutDirty_ = true;
    }
    if (ctrl && (pressed(ImGuiKey_Minus, true) || pressed(ImGuiKey_KeypadSubtract, true))) {
        state_.zoom = std::max(0.5f, state_.zoom / 1.1f);
        layoutDirty_ = true;
    }
    if (ctrl && pressed(ImGuiKey_0)) {
        state_.zoom = 1;
        layoutDirty_ = true;
    }
    if (!loaded_) return;
    if (ctrl && pressed(ImGuiKey_S) && modified()) save();
    if (ctrl && (pressed(ImGuiKey_Z, true) && !shift)) {
        if (hist_.Undo(score_, caret_)) afterEdit();
    }
    if (ctrl && (pressed(ImGuiKey_Y, true) || (shift && pressed(ImGuiKey_Z, true)))) {
        if (hist_.Redo(score_, caret_)) afterEdit();
    }
    if (ctrl && pressed(ImGuiKey_L)) {
        loop_ = !loop_;
        applyRange();
    }
    if (pressed(ImGuiKey_Space)) togglePlay();
    if (ctrl && pressed(ImGuiKey_G)) goToRequested_ = true;
    // Speed in steps of 5%.
    if (!ctrl && !alt && (pressed(ImGuiKey_LeftBracket, true) || pressed(ImGuiKey_RightBracket, true))) {
        double d = pressed(ImGuiKey_RightBracket, true) ? 0.05 : -0.05;
        speed_ = std::clamp(std::round((speed_ + d) * 20) / 20, 0.25, 1.5);
        player_.SetSpeed(speed_);
        message("Speed " + std::to_string(int(std::lround(speed_ * 100))) + "%");
    }
    // The loop moves on or back by its own length, for practising a run a
    // few bars at a time.
    if (!ctrl && alt && !editMode_ && vs_.hasSelection && (pressed(ImGuiKey_LeftArrow, true) || pressed(ImGuiKey_RightArrow, true))) {
        int dir = pressed(ImGuiKey_RightArrow, true) ? 1 : -1;
        int a = barOfTick(vs_.selFrom), z = barOfTick(std::max(vs_.selFrom, vs_.selTo - 1));
        int n = z - a + 1;
        int na = std::clamp(a + dir * n, 0, std::max(0, score_.Bars() - n));
        const auto& mbs = score_.masterBars;
        setSelection(mbs[size_t(na)].start, mbs[size_t(na + n - 1)].start + mbs[size_t(na + n - 1)].Duration());
        player_.Seek(selectionStart());
        ensureVisible(na, false);
        lastUserScroll_ = -10;
        return;
    }
    if (pressed(ImGuiKey_Home) && !ctrl) {
        player_.Seek(selectionStart());
        if (!vs_.hasSelection) wantScrollY_ = 0;
    }
    if (pressed(ImGuiKey_Escape)) {
        if (vs_.hasSelection) clearSelection();
        else if (editMode_) editMode_ = false;
    }
    if (!ctrl && !alt && pressed(ImGuiKey_M)) {
        state_.metronome = !state_.metronome;
        player_.SetClick(state_.metronome);
    }
    if (!ctrl && !alt && pressed(ImGuiKey_E)) {
        editMode_ = !editMode_;
        pendingDigit_ = -1;
        if (editMode_) {
            setHighway(false);
            ClampCaret(score_, caret_);
            ensureVisible(caret_.bar, false);
        }
        return;
    }
    if (editMode_) {
        editKeys();
        return;
    }
    if (!ctrl && !alt && pressed(ImGuiKey_C)) {
        state_.countIn = !state_.countIn;
        player_.SetCountIn(state_.countIn);
    }
    if (!ctrl && !alt && pressed(ImGuiKey_H)) {
        if (ImGui::GetIO().KeyShift) {
            state_.highwayStyle = (state_.highwayStyle + 1) % 3;
            setHighway(true);
        } else {
            setHighway(!view_.highway);
        }
    }
    if (!ctrl && !alt && pressed(ImGuiKey_V)) {
        view_.horizontal = !view_.horizontal;
        layoutDirty_ = true;
    }
    // Arrows step a bar through what's played.
    if (pressed(ImGuiKey_LeftArrow, true) || pressed(ImGuiKey_RightArrow, true)) {
        int dir = pressed(ImGuiKey_RightArrow, true) ? 1 : -1;
        int play = std::max(0, seq_.PlayAt(player_.Position()));
        double into = player_.Position() - seq_.plays[size_t(play)].sec;
        if (dir < 0 && into > 0.6) dir = 0;  // back to this bar's start first
        int to = std::clamp(play + dir, 0, int(seq_.plays.size()) - 1);
        player_.Seek(seq_.plays[size_t(to)].sec);
        int bar = seq_.plays[size_t(to)].bar;
        ensureVisible(bar, false);
        lastUserScroll_ = -10;
    }
}

void App::editKeys() {
    ImGuiIO& io = ImGui::GetIO();
    auto pressed = [](ImGuiKey key, bool repeat = true) { return ImGui::IsKeyPressed(key, repeat); };
    const bool ctrl = io.KeyCtrl, alt = io.KeyAlt, shift = io.KeyShift;
    ClampCaret(score_, caret_);
    Caret before = caret_;
    // Moving.
    if (alt && pressed(ImGuiKey_UpArrow)) {
        if (!edit([&] { return MoveString(score_, caret_, +1); })) message("Can't move it up a string", true);
    } else if (alt && pressed(ImGuiKey_DownArrow)) {
        if (!edit([&] { return MoveString(score_, caret_, -1); })) message("Can't move it down a string", true);
    } else if (pressed(ImGuiKey_UpArrow)) {
        caret_.string = std::min(caret_.string + 1, std::max(1, score_.tracks[size_t(caret_.track)].staves[size_t(caret_.staff)].Strings()));
    } else if (pressed(ImGuiKey_DownArrow)) {
        caret_.string = std::max(1, caret_.string - 1);
    } else if (ctrl && pressed(ImGuiKey_LeftArrow)) {
        CaretNextBar(score_, caret_, -1);
    } else if (ctrl && pressed(ImGuiKey_RightArrow)) {
        CaretNextBar(score_, caret_, +1);
    } else if (pressed(ImGuiKey_LeftArrow)) {
        CaretNextBeat(score_, caret_, -1);
    } else if (pressed(ImGuiKey_RightArrow)) {
        CaretNextBeat(score_, caret_, +1);
    } else if (pressed(ImGuiKey_PageDown) || pressed(ImGuiKey_PageUp)) {
        // Between the staves of a track and between tracks shown.
        int dir = pressed(ImGuiKey_PageDown) ? 1 : -1;
        std::vector<std::pair<int, int>> rows;
        for (const auto& v : view_.tracks)
            for (int s = 0; s < int(score_.tracks[size_t(v.track)].staves.size()); s++) rows.push_back({v.track, s});
        auto it = std::find(rows.begin(), rows.end(), std::make_pair(caret_.track, caret_.staff));
        int i = it == rows.end() ? 0 : int(it - rows.begin()) + dir;
        i = std::clamp(i, 0, int(rows.size()) - 1);
        caret_.track = rows[size_t(i)].first;
        caret_.staff = rows[size_t(i)].second;
        ClampCaret(score_, caret_);
    }
    if (caret_.bar != before.bar || caret_.beat != before.beat || caret_.track != before.track) {
        pendingDigit_ = -1;
        ensureVisible(caret_.bar, false);
        if (!player_.Playing()) {
            const Staff& st = score_.tracks[size_t(caret_.track)].staves[size_t(caret_.staff)];
            const auto& beats = st.bars[size_t(caret_.bar)].voices[size_t(caret_.voice)].beats;
            seekTick(score_.masterBars[size_t(caret_.bar)].start + beats[size_t(caret_.beat)].start);
        }
    }
    if (caret_.string != before.string) pendingDigit_ = -1;
    if (shift && pressed(ImGuiKey_Delete, false)) {
        Caret c = caret_;
        edit([&] { return DeleteBeat(score_, c); });
        caret_ = c;
        ClampCaret(score_, caret_);
        return;
    }
    if (ctrl || alt) {
        if (ctrl && pressed(ImGuiKey_Delete)) {
            Caret c = caret_;
            edit([&] { return DeleteBeat(score_, c); });
            caret_ = c;
            ClampCaret(score_, caret_);
        }
        return;
    }
    // Frets: a second digit soon after the first makes 10 and up.
    for (int d = 0; d <= 9; d++) {
        if (!pressed(ImGuiKey(ImGuiKey_0 + d), false) && !pressed(ImGuiKey(ImGuiKey_Keypad0 + d), false)) continue;
        int fret = d;
        bool same = pendingDigit_ >= 0 && now_ - pendingDigitAt_ < kDigitWait && pendingCaret_.bar == caret_.bar &&
                    pendingCaret_.beat == caret_.beat && pendingCaret_.string == caret_.string && pendingCaret_.track == caret_.track;
        if (same && pendingDigit_ * 10 + d <= kMaxFret) {
            fret = pendingDigit_ * 10 + d;
            hist_.MergeNext();  // "12" is one step to undo
        }
        if (edit([&] { return SetFret(score_, caret_, fret); }) || true) {
            pendingDigit_ = fret < 10 ? d : -1;
            pendingDigitAt_ = now_;
            pendingCaret_ = caret_;
        }
        if (!Editable(score_.tracks[size_t(caret_.track)].staves[size_t(caret_.staff)]))
            message("Only stringed tracks with tab can be edited", true);
    }
    if (pressed(ImGuiKey_Delete, false) || pressed(ImGuiKey_Backspace, false)) edit([&] { return DeleteNote(score_, caret_); });
    if (pressed(ImGuiKey_KeypadAdd, false) || pressed(ImGuiKey_Equal, false))  // = or + on the main row
        edit([&] { return ChangeDuration(score_, caret_, +1); });
    if (pressed(ImGuiKey_KeypadSubtract, false) || pressed(ImGuiKey_Minus, false)) edit([&] { return ChangeDuration(score_, caret_, -1); });
    if (pressed(ImGuiKey_Period, false) || pressed(ImGuiKey_KeypadDecimal, false)) edit([&] { return ToggleDot(score_, caret_); });
    if (pressed(ImGuiKey_Slash, false) || pressed(ImGuiKey_KeypadDivide, false)) edit([&] { return ToggleTriplet(score_, caret_); });
    if (pressed(ImGuiKey_Insert, false)) edit([&] { return InsertBeat(score_, caret_); });
    if (pressed(ImGuiKey_R, false)) edit([&] { return MakeRest(score_, caret_); });
    struct {
        ImGuiKey key;
        Effect effect;
    } techniques[] = {
        // Guitar Pro 7's keys, and a few easier to remember.
        {ImGuiKey_H, Effect::HammerPull}, {ImGuiKey_S, Effect::Slide},    {ImGuiKey_B, Effect::Bend},
        {ImGuiKey_V, Effect::Vibrato},    {ImGuiKey_P, Effect::PalmMute}, {ImGuiKey_X, Effect::Dead},
        {ImGuiKey_O, Effect::Ghost},      {ImGuiKey_G, Effect::Ghost},    {ImGuiKey_I, Effect::LetRing},
        {ImGuiKey_L, Effect::Tie},        {ImGuiKey_T, Effect::Tie},      {ImGuiKey_Semicolon, Effect::Accent},
        {ImGuiKey_A, Effect::Accent}};
    for (const auto& t : techniques)
        if (pressed(t.key, false)) edit([&] { return ToggleEffect(score_, caret_, t.effect); });
}

}  // namespace fw
