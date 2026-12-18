// Guitar Pro 6 (.gpx) and 7–8 (.gp) files. Both hold score.gpif, an XML
// document: GPX in its own compressed file system (BCFZ), GP7 in a zip.
// A port of alphaTab's GpxFileSystem and GpifParser, keeping what the
// model holds.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <map>
#include <sstream>
#include <unordered_map>

#include "gp.h"
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include "miniz/miniz.h"
#include "pugixml/pugixml.hpp"

namespace fw {
namespace {

// --- GPX's file system ---

class BitReader {
public:
    explicit BitReader(const std::vector<uint8_t>& d, size_t start) : d_(d), byte_(start) {}
    bool AtEnd() const { return byte_ >= d_.size(); }
    int Bit() {
        if (byte_ >= d_.size()) throw std::out_of_range("end");
        int v = (d_[byte_] >> (7 - bit_)) & 1;
        if (++bit_ == 8) {
            bit_ = 0;
            byte_++;
        }
        return v;
    }
    int Bits(int n) {
        int v = 0;
        for (int i = n - 1; i >= 0; i--) v |= Bit() << i;
        return v;
    }
    int BitsReversed(int n) {
        int v = 0;
        for (int i = 0; i < n; i++) v |= Bit() << i;
        return v;
    }

private:
    const std::vector<uint8_t>& d_;
    size_t byte_;
    int bit_ = 0;
};

int32_t le32(const std::vector<uint8_t>& d, size_t at) {
    if (at + 4 > d.size()) return 0;
    return int32_t(d[at] | d[at + 1] << 8 | d[at + 2] << 16 | uint32_t(d[at + 3]) << 24);
}

// decompressBcfz undoes GPX's compression: a bit stream of literal runs
// and back references. data starts after the "BCFZ" header.
std::vector<uint8_t> decompressBcfz(const std::vector<uint8_t>& data) {
    int32_t expected = le32(data, 4);
    if (expected < 0 || expected > 64 << 20) throw FormatError("bad GPX size");
    std::vector<uint8_t> out;
    out.reserve(size_t(expected));
    BitReader r(data, 8);
    try {
        while (int32_t(out.size()) < expected) {
            if (r.Bits(1) == 1) {
                int word = r.Bits(4);
                int offset = r.BitsReversed(word);
                int size = r.BitsReversed(word);
                if (offset <= 0 || size_t(offset) > out.size()) throw FormatError("bad GPX back reference");
                size_t from = out.size() - size_t(offset);
                int n = std::min(offset, size);
                for (int i = 0; i < n; i++) out.push_back(out[from + size_t(i)]);
            } else {
                int size = r.BitsReversed(2);
                for (int i = 0; i < size; i++) out.push_back(uint8_t(r.Bits(8)));
            }
        }
    } catch (const std::out_of_range&) {
    }
    return out;
}

// gpxFile finds a file in an uncompressed GPX file system (after "BCFS").
std::string gpxFile(const std::vector<uint8_t>& fs, const std::string& want) {
    const size_t sector = 4096;
    for (size_t off = sector; off + 3 < fs.size(); off += sector) {
        if (le32(fs, off) != 2) continue;
        std::string name;
        for (size_t i = 0; i < 127 && off + 4 + i < fs.size() && fs[off + 4 + i]; i++) name += char(fs[off + 4 + i]);
        int32_t size = le32(fs, off + 140);
        std::string data;
        size_t ptr = off + 148;
        for (int k = 0;; k++) {
            int32_t s = le32(fs, ptr + 4 * size_t(k));
            if (s <= 0) break;
            size_t at = size_t(s) * sector;
            if (at >= fs.size()) break;
            if (name == want) data.append(reinterpret_cast<const char*>(fs.data() + at), std::min(sector, fs.size() - at));
            off = at;  // as alphaTab: carry on after the file's last sector
        }
        if (name == want) {
            if (size >= 0 && size_t(size) < data.size()) data.resize(size_t(size));
            return data;
        }
    }
    return {};
}

// --- score.gpif ---

std::vector<std::string> split(const char* s) {
    std::vector<std::string> out;
    std::istringstream in(s ? s : "");
    std::string w;
    while (in >> w) out.push_back(w);
    return out;
}

int toInt(const char* s, int def = 0) {
    if (!s || !*s) return def;
    char* end;
    long v = std::strtol(s, &end, 10);
    return end == s ? def : int(v);
}

double toFloat(const char* s, double def = 0) {
    if (!s || !*s) return def;
    char* end;
    double v = std::strtod(s, &end);
    return end == s ? def : v;
}

const char* text(pugi::xml_node n) { return n.text().get(); }

struct Rhythm {
    int duration = 4, dots = 0, num = 1, den = 1;
};

std::vector<int> tuningOf(pugi::xml_node prop) {
    auto parts = split(text(prop.child("Pitches")));
    if (parts.size() > 12) parts.resize(12);
    std::vector<int> t(parts.size());
    for (size_t i = 0; i < parts.size(); i++) t[parts.size() - 1 - i] = std::clamp(toInt(parts[i].c_str()), 0, 127);
    return t;
}

std::string lower(std::string s) {
    for (auto& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

int finger(const char* s) {
    std::string f = s;
    return f == "P" ? 0 : f == "I" ? 1 : f == "M" ? 2 : f == "A" ? 3 : f == "C" ? 4 : -1;
}

// Bend and whammy values are in percent of a tone (100 is a full bend),
// offsets in percent of the note.
int bendValue(pugi::xml_node p) { return int(toFloat(text(p.child("Float"))) / 25); }
int bendOffset(pugi::xml_node p) { return int(std::lround(toFloat(text(p.child("Float"))) * 60 / 100)); }

// BendShape collects a bend's or whammy's points as score.gpif gives them.
// A whammy's middle can be a dip below zero, so "no middle" is its own value.
constexpr int kNoMiddle = -1000000;
struct BendShape {
    bool on = false;
    int originValue = 0, originOffset = 0, middleValue = kNoMiddle, middle1 = -1, middle2 = -1, destValue = 0, destOffset = 60;
    std::vector<BendPoint> Points() const {
        std::vector<BendPoint> pts;
        if (!on) return pts;
        pts.push_back({originOffset, originValue});
        if (middleValue != kNoMiddle) {
            if (middle1 >= 0) pts.push_back({middle1, middleValue});
            if (middle2 >= 0) pts.push_back({middle2, middleValue});
            if (middle1 < 0 && middle2 < 0) pts.push_back({30, middleValue});
        }
        pts.push_back({destOffset, destValue});
        return pts;
    }
};

Direction directionNamed(const std::string& n, bool& ok) {
    ok = true;
    for (int d = 0; d < int(Direction::Count); d++)
        if (n == DirectionName(Direction(d))) return Direction(d);
    ok = false;
    return Direction::Fine;
}

class Gpif {
public:
    Score Parse(const std::string& xml) {
        pugi::xml_document doc;
        if (!doc.load_buffer(xml.data(), xml.size())) throw FormatError("couldn't read score.gpif");
        pugi::xml_node root = doc.child("GPIF");
        if (!root) throw FormatError("no GPIF in score.gpif");
        auto sc = root.child("Score");
        s_.title = text(sc.child("Title"));
        s_.subtitle = text(sc.child("SubTitle"));
        s_.artist = text(sc.child("Artist"));
        s_.album = text(sc.child("Album"));
        s_.words = text(sc.child("Words"));
        s_.music = text(sc.child("Music"));
        if (auto wm = sc.child("WordsAndMusic"); wm && *text(wm)) s_.words = s_.music = text(wm);
        s_.copyright = text(sc.child("Copyright"));
        s_.tab = text(sc.child("Tabber"));
        s_.instructions = text(sc.child("Instructions"));
        s_.notices = text(sc.child("Notices"));

        auto mt = root.child("MasterTrack");
        trackOrder_ = split(text(mt.child("Tracks")));
        for (auto a : mt.child("Automations").children("Automation")) {
            if (std::strcmp(text(a.child("Type")), "Tempo") != 0) continue;
            int bar = toInt(text(a.child("Bar")));
            auto parts = split(text(a.child("Value")));
            if (parts.empty()) continue;
            double v = toFloat(parts[0].c_str());
            int ref = parts.size() > 1 ? toInt(parts[1].c_str()) : 1;
            static const double refs[] = {1, 0.5, 1, 1.5, 2, 3};
            if (ref < 1 || ref > 5) ref = 2;
            tempos_[bar].push_back({toFloat(text(a.child("Position"))), v * refs[ref], text(a.child("Text")),
                                    std::strcmp(text(a.child("Linear")), "true") == 0});
            // Played, not written: as Shredline saves the tempo changes
            // that follow a recording or a performance.
            tempos_[bar].back().hidden = std::strcmp(text(a.child("Visible")), "false") == 0;
        }

        for (auto t : root.child("Tracks").children("Track")) parseTrack(t);
        for (auto m : root.child("MasterBars").children("MasterBar")) parseMasterBar(m);
        for (auto b : root.child("Bars").children("Bar")) parseBar(b);
        for (auto v : root.child("Voices").children("Voice")) beatsOfVoice_[v.attribute("id").value()] = split(text(v.child("Beats")));
        for (auto b : root.child("Beats").children("Beat")) parseBeat(b);
        for (auto n : root.child("Notes").children("Note")) parseNote(n);
        for (auto r : root.child("Rhythms").children("Rhythm")) parseRhythm(r);
        build();
        auto src = std::make_shared<Source>();
        src->gpif = xml;
        s_.source = src;
        return std::move(s_);
    }

private:
    struct TrackInfo {
        Track track;
        std::map<std::string, std::string> chordNames;  // diagram id → name
        std::map<std::string, int> soundPrograms;       // sound path → program
        std::map<int, int> programAtBar;                // from Sound automations
        std::vector<LyricLine> lyrics;
    };

    void parseTrack(pugi::xml_node node) {
        TrackInfo info;
        Track& t = info.track;
        std::string id = node.attribute("id").value();
        t.srcId = id;
        t.staves.emplace_back();
        bool haveSound = false;
        std::string instrument = node.child("Instrument").attribute("ref").value();
        bool grand = instrument.size() >= 3 && (instrument.compare(instrument.size() - 3, 3, "-gs") == 0 ||
                                                 instrument.find("GrandStaff") != std::string::npos);
        int transpose = 0;
        bool haveTranspose = false;
        for (auto c : node.children()) {
            std::string n = c.name();
            if (n == "Name") t.name = text(c);
            else if (n == "ShortName") t.shortName = text(c);
            else if (n == "Color") {
                auto parts = split(text(c));
                if (parts.size() >= 3)
                    t.color = uint32_t(toInt(parts[0].c_str()) & 255) << 16 | uint32_t(toInt(parts[1].c_str()) & 255) << 8 |
                              uint32_t(toInt(parts[2].c_str()) & 255);
            } else if (n == "Properties") {
                for (auto p : c.children("Property")) trackProperty(info, t.staves[0], p, true);
            } else if (n == "GeneralMidi" || n == "MidiConnection" || n == "MIDISettings") {
                if (auto p = c.child("Program")) t.program = toInt(text(p));
                if (auto p = c.child("Port")) t.port = toInt(text(p));
                if (auto p = c.child("PrimaryChannel")) t.channel = toInt(text(p));
                if (std::strcmp(c.attribute("table").value(), "Percussion") == 0) t.staves[0].percussion = true;
            } else if (n == "InstrumentSet") {
                if (std::strcmp(text(c.child("Type")), "drumKit") == 0) t.staves[0].percussion = true;
                auto& arts = articulations_[id];
                for (auto e : c.child("Elements").children("Element"))
                    for (auto a : e.child("Articulations").children("Articulation"))
                        arts.push_back(toInt(text(a.child("OutputMidiNumber")), 38));
            } else if (n == "Sounds") {
                for (auto snd : c.children("Sound")) {
                    auto midi = snd.child("MIDI");
                    int program = toInt(text(midi.child("Program")));
                    info.soundPrograms[text(snd.child("Path"))] = program;
                    if (haveSound) continue;
                    t.program = program;
                    t.bank = (toInt(text(midi.child("MSB"))) & 127) << 7 | toInt(text(midi.child("LSB")));
                    haveSound = true;
                }
            } else if (n == "Automations") {
                for (auto a : c.children("Automation")) {
                    if (std::strcmp(text(a.child("Type")), "Sound") != 0) continue;
                    soundAutomations_.push_back({id, toInt(text(a.child("Bar"))), text(a.child("Value"))});
                }
            } else if (n == "PlaybackState") {
                t.mute = std::strcmp(text(c), "Mute") == 0;
                t.solo = std::strcmp(text(c), "Solo") == 0;
            } else if (n == "RSE") {
                auto params = split(text(c.child("ChannelStrip").child("Parameters")));
                if (params.size() > 12) {
                    t.balance = int(std::floor(toFloat(params[11].c_str(), 0.5) * 16));
                    t.volume = int(std::floor(toFloat(params[12].c_str(), 0.9) * 16));
                }
            } else if (n == "Transpose") {
                transpose = toInt(text(c.child("Octave"))) * 12 + toInt(text(c.child("Chromatic")));
                haveTranspose = true;
            } else if (n == "PartSounding") {
                if (auto tp = c.child("TranspositionPitch")) {
                    transpose = toInt(text(tp));
                    haveTranspose = true;
                }
            } else if (n == "Lyrics") {
                for (auto l : c.children("Line")) {
                    LyricLine line{toInt(text(l.child("Offset"))), text(l.child("Text"))};
                    if (!line.text.empty()) info.lyrics.push_back(line);
                }
            } else if (n == "Staves") {
                size_t k = 0;
                for (auto st : c.children("Staff")) {
                    if (k >= t.staves.size()) {
                        t.staves.push_back(t.staves[0]);
                        t.staves.back().chords.clear();
                    }
                    for (auto p : st.child("Properties").children("Property")) trackProperty(info, t.staves[k], p, false);
                    k++;
                }
            }
        }
        if (grand && t.staves.size() < 2) t.staves.push_back(t.staves[0]);
        for (auto& st : t.staves) {
            st.percussion = t.staves[0].percussion;
            if (haveTranspose) st.transpose = transpose;
            if (st.percussion) st.showTab = false;
            if (st.tuning.empty() || st.percussion) st.showTab = false;
        }
        trackStaves_[id] = int(t.staves.size());
        tracksById_[id] = std::move(info);
    }

    void trackProperty(TrackInfo& info, Staff& st, pugi::xml_node p, bool trackLevel) {
        std::string name = p.attribute("name").value();
        if (name == "Tuning") {
            st.tuning = tuningOf(p);
            if (trackLevel)
                for (auto& s : info.track.staves) s.tuning = st.tuning;
        } else if (name == "CapoFret") {
            st.capo = std::clamp(toInt(text(p.child("Fret"))), 0, 24);
        } else if (name == "DiagramCollection" || name == "ChordCollection") {
            for (auto item : p.child("Items").children("Item")) {
                Chord ch;
                ch.name = item.attribute("name").value();
                info.chordNames[item.attribute("id").value()] = ch.name;
                if (auto d = item.child("Diagram")) {
                    int strings = toInt(d.attribute("stringCount").value(), 6);
                    int base = toInt(d.attribute("baseFret").value());
                    ch.firstFret = base + 1;
                    ch.frets.assign(size_t(std::max(0, std::min(strings, 12))), -1);
                    for (auto f : d.children("Fret")) {
                        int s = toInt(f.attribute("string").value());
                        int idx = strings - s - 1;
                        if (idx >= 0 && idx < int(ch.frets.size())) ch.frets[size_t(idx)] = base + toInt(f.attribute("fret").value());
                    }
                }
                bool have = false;
                for (auto& x : st.chords) have |= x.name == ch.name;
                if (!have && !ch.name.empty()) st.chords.push_back(std::move(ch));
            }
        }
    }

    void parseMasterBar(pugi::xml_node node) {
        MasterBar mb;
        mb.index = int(s_.masterBars.size());
        if (!s_.masterBars.empty()) {
            mb.keySignature = s_.masterBars.back().keySignature;
            mb.minor = s_.masterBars.back().minor;
        }
        for (auto c : node.children()) {
            std::string n = c.name();
            if (n == "Time") {
                std::string t = text(c);
                size_t slash = t.find('/');
                mb.numerator = toInt(t.substr(0, slash).c_str(), 4);
                mb.denominator = slash == std::string::npos ? 4 : toInt(t.substr(slash + 1).c_str(), 4);
                if (mb.numerator <= 0) mb.numerator = 4;
                if (mb.denominator <= 0) mb.denominator = 4;
            } else if (n == "Section") {
                mb.hasSection = true;
                mb.section = text(c.child("Text"));
                mb.sectionLetter = text(c.child("Letter"));
            } else if (n == "Repeat") {
                std::string start = c.attribute("start").value(), end = c.attribute("end").value();
                if (lower(start) == "true") mb.repeatStart = true;
                if (lower(end) == "true" && *c.attribute("count").value()) mb.repeatCount = toInt(c.attribute("count").value(), 1);
            } else if (n == "AlternateEndings") {
                int mask = 0;
                for (auto& e : split(text(c))) {
                    int k = toInt(e.c_str());
                    if (k >= 1 && k <= 31) mask |= 1 << (k - 1);
                }
                mb.alternateEndings = mask;
            } else if (n == "Bars") {
                barsOfMasterBar_.push_back(split(text(c)));
            } else if (n == "Key") {
                mb.keySignature = std::clamp(toInt(text(c.child("AccidentalCount"))), -7, 7);
                mb.minor = lower(text(c.child("Mode"))) == "minor";
            } else if (n == "TripletFeel") {
                std::string f = text(c);
                mb.tripletFeel = f == "Triplet8th"     ? TripletFeel::Eighth
                                 : f == "Triplet16th"  ? TripletFeel::Sixteenth
                                 : f == "Dotted8th"    ? TripletFeel::Dotted8th
                                 : f == "Dotted16th"   ? TripletFeel::Dotted16th
                                 : f == "Scottish8th"  ? TripletFeel::Scottish8th
                                 : f == "Scottish16th" ? TripletFeel::Scottish16th
                                                       : TripletFeel::None;
            } else if (n == "DoubleBar") {
                mb.doubleBar = true;
            } else if (n == "FreeTime") {
                mb.freeTime = true;
            } else if (n == "Fermatas") {
                mb.fermata = c.child("Fermata");
            } else if (n == "Directions") {
                for (auto d : c.children()) {
                    bool ok;
                    Direction dir = directionNamed(text(d), ok);
                    if (ok) mb.directions.push_back(dir);
                }
            }
        }
        if (barsOfMasterBar_.size() < s_.masterBars.size() + 1) barsOfMasterBar_.emplace_back();
        s_.masterBars.push_back(mb);
    }

    void parseBar(pugi::xml_node node) {
        std::string id = node.attribute("id").value();
        voicesOfBar_[id] = split(text(node.child("Voices")));
        std::string clef = text(node.child("Clef"));
        clefOfBar_[id] = clef == "F4" ? Clef::Bass : clef == "Neutral" ? Clef::Neutral : Clef::Treble;
    }

    void parseBeat(pugi::xml_node node) {
        Beat b;
        std::string id = node.attribute("id").value();
        b.srcId = id;
        BendShape whammy;
        for (auto c : node.children()) {
            std::string n = c.name();
            if (n == "Notes") notesOfBeat_[id] = split(text(c));
            else if (n == "Rhythm") rhythmOfBeat_[id] = c.attribute("ref").value();
            else if (n == "GraceNotes") b.grace = std::strcmp(text(c), "OnBeat") == 0 ? Grace::OnBeat : Grace::BeforeBeat;
            else if (n == "Tremolo") {
                std::string t = text(c);
                b.tremoloPicking = t == "1/2" ? 8 : t == "1/4" ? 16 : 32;
            } else if (n == "Fadding") b.fadeIn = std::strcmp(text(c), "FadeIn") == 0;
            else if (n == "Chord") chordOfBeat_[id] = text(c);
            else if (n == "FreeText") b.text = text(c);
            else if (n == "Arpeggio") b.brush = std::strcmp(text(c), "Up") == 0 ? Stroke::Up : Stroke::Down;
            else if (n == "Lyrics") b.lyric = text(c.child("Line"));
            else if (n == "Dynamic") {
                static const char* names[] = {"PPP", "PP", "P", "MP", "MF", "F", "FF", "FFF"};
                for (int i = 0; i < 8; i++)
                    if (std::strcmp(text(c), names[i]) == 0) dynamicOfBeat_[id] = Dynamic(i);
            } else if (n == "Whammy") {
                whammy.on = true;
                whammy.originValue = int(toFloat(c.attribute("originValue").value()) / 25);
                whammy.middleValue = int(toFloat(c.attribute("middleValue").value()) / 25);
                whammy.destValue = int(toFloat(c.attribute("destinationValue").value()) / 25);
                whammy.originOffset = int(std::lround(toFloat(c.attribute("originOffset").value()) * 0.6));
                whammy.middle1 = int(std::lround(toFloat(c.attribute("middleOffset1").value()) * 0.6));
                whammy.middle2 = int(std::lround(toFloat(c.attribute("middleOffset2").value()) * 0.6));
                whammy.destOffset = int(std::lround(toFloat(c.attribute("destinationOffset").value(), 100) * 0.6));
            } else if (n == "Properties") {
                for (auto p : c.children("Property")) {
                    std::string pn = p.attribute("name").value();
                    if (pn == "Slapped" && p.child("Enable")) b.slap = true;
                    else if (pn == "Popped" && p.child("Enable")) b.pop = true;
                    else if (pn == "VibratoWTremBar") b.whammyVibrato = true;
                    else if (pn == "Brush") b.brush = std::strcmp(text(p.child("Direction")), "Up") == 0 ? Stroke::Up : Stroke::Down;
                    else if (pn == "PickStroke") b.pick = std::strcmp(text(p.child("Direction")), "Up") == 0 ? Stroke::Up : Stroke::Down;
                    else if (pn == "WhammyBar") whammy.on = true;
                    else if (pn == "WhammyBarOriginValue") whammy.originValue = bendValue(p);
                    else if (pn == "WhammyBarOriginOffset") whammy.originOffset = bendOffset(p);
                    else if (pn == "WhammyBarMiddleValue") whammy.middleValue = bendValue(p);
                    else if (pn == "WhammyBarMiddleOffset1") whammy.middle1 = bendOffset(p);
                    else if (pn == "WhammyBarMiddleOffset2") whammy.middle2 = bendOffset(p);
                    else if (pn == "WhammyBarDestinationValue") whammy.destValue = bendValue(p);
                    else if (pn == "WhammyBarDestinationOffset") whammy.destOffset = bendOffset(p);
                }
            }
        }
        b.whammy = whammy.Points();
        beatById_[id] = std::move(b);
    }

    void parseNote(pugi::xml_node node) {
        Note n;
        std::string id = node.attribute("id").value();
        n.srcId = id;
        BendShape bend;
        for (auto c : node.children()) {
            std::string name = c.name();
            if (name == "LetRing") n.letRing = true;
            else if (name == "Tie") {
                if (lower(c.attribute("destination").value()) == "true") n.tieDestination = true;
            } else if (name == "Vibrato") n.vibrato = true;
            else if (name == "Accent") {
                int f = toInt(text(c));
                n.staccato = f & 1;
                if (f & 4) n.accent = Accent::Heavy;
                if (f & 8) n.accent = Accent::Normal;
            } else if (name == "AntiAccent") n.ghost = true;
            else if (name == "Trill") {
                trillPitch_[id] = toInt(text(c), -1);  // a pitch; made a fret once the string's known
                if (n.trillSpeed == 0) n.trillSpeed = 16;
            } else if (name == "XProperties") {
                // 688062467 is the trill's speed: each trilled note's length
                // at 480 ticks a quarter (120 a 16th, 60 a 32nd, 30 a 64th).
                for (auto x : c.children("XProperty"))
                    if (std::string(x.attribute("id").value()) == "688062467") {
                        int v = toInt(text(x.child("Int")), 0);
                        if (v > 0) n.trillSpeed = std::clamp(int(std::lround(1920.0 / v)), 4, 128);
                    }
            } else if (name == "LeftFingering") n.leftFinger = finger(text(c));
            else if (name == "RightFingering") n.rightFinger = finger(text(c));
            else if (name == "InstrumentArticulation") drums_[id].articulation = toInt(text(c), -1);
            else if (name == "Properties") {
                for (auto p : c.children("Property")) {
                    std::string pn = p.attribute("name").value();
                    if (pn == "String") n.string = toInt(text(p.child("String"))) + 1;
                    else if (pn == "Element") drums_[id].element = toInt(text(p.child("Element")), -1);
                    else if (pn == "Variation") drums_[id].variation = toInt(text(p.child("Variation")), 0);
                    else if (pn == "Fret") n.fret = toInt(text(p.child("Fret")));
                    else if (pn == "Tapped") tapped_[id] = true;
                    else if (pn == "HarmonicType") {
                        std::string h = lower(text(p.child("HType")));
                        n.harmonic = h == "natural"      ? Harmonic::Natural
                                     : h == "artificial" ? Harmonic::Artificial
                                     : h == "pinch"      ? Harmonic::Pinch
                                     : h == "tap"        ? Harmonic::Tap
                                     : h == "semi"       ? Harmonic::Semi
                                     : h == "feedback"   ? Harmonic::Feedback
                                                         : Harmonic::None;
                    } else if (pn == "HarmonicFret") n.harmonicFret = toFloat(text(p.child("HFret")));
                    else if (pn == "Muted" && p.child("Enable")) n.dead = true;
                    else if (pn == "PalmMuted" && p.child("Enable")) n.palmMute = true;
                    else if (pn == "Bended") bend.on = true;
                    else if (pn == "BendOriginValue") bend.originValue = bendValue(p);
                    else if (pn == "BendOriginOffset") bend.originOffset = bendOffset(p);
                    else if (pn == "BendMiddleValue") bend.middleValue = bendValue(p);
                    else if (pn == "BendMiddleOffset1") bend.middle1 = bendOffset(p);
                    else if (pn == "BendMiddleOffset2") bend.middle2 = bendOffset(p);
                    else if (pn == "BendDestinationValue") bend.destValue = bendValue(p);
                    else if (pn == "BendDestinationOffset") bend.destOffset = bendOffset(p);
                    else if (pn == "HopoOrigin" && p.child("Enable")) n.hammerPullOrigin = true;
                    else if (pn == "Midi") pitch_[id] = toInt(text(p.child("Number")), -1);
                    else if (pn == "Octave") octave_[id] = toInt(text(p.child("Number")));
                    else if (pn == "Tone") tone_[id] = toInt(text(p.child("Step")));
                    if (pn == "ConcertPitch" && !pitch_.count(id)) {
                        // A pitch without string or fret (keyboards, voices):
                        // step, accidental and octave.
                        auto pt = p.child("Pitch");
                        std::string step = text(pt.child("Step")), acc = text(pt.child("Accidental"));
                        static const int steps[7] = {9, 11, 0, 2, 4, 5, 7};  // A B C D E F G
                        if (!step.empty() && step[0] >= 'A' && step[0] <= 'G') {
                            int semis = steps[step[0] - 'A'] + (acc == "#" ? 1 : acc == "x" ? 2 : acc == "b" ? -1 : acc == "bb" ? -2 : 0);
                            int oct = toInt(text(pt.child("Octave")), -100);
                            if (oct > -100) concert_[id] = oct * 12 + semis;
                        }
                    }
                    if (pn == "TransposedPitch" || (pn == "ConcertPitch" && n.spell == 0)) {
                        std::string a = text(p.child("Pitch").child("Accidental"));
                        n.spell = a == "#" || a == "x" ? 1 : a == "b" || a == "bb" ? -1 : 0;
                    } else if (pn == "Slide") {
                        int f = toInt(text(p.child("Flags")));
                        if (f & 1) n.slideOut = Slide::Shift;
                        else if (f & 2) n.slideOut = Slide::Legato;
                        else if (f & 4) n.slideOut = Slide::OutDown;
                        else if (f & 8) n.slideOut = Slide::OutUp;
                        if (f & 16) n.slideIn = Slide::IntoFromBelow;
                        else if (f & 32) n.slideIn = Slide::IntoFromAbove;
                        if (f & 64) n.slideOut = Slide::PickDown;
                        else if (f & 128) n.slideOut = Slide::PickUp;
                    }
                }
            }
        }
        n.bend = bend.Points();
        noteById_[id] = std::move(n);
    }

    void parseRhythm(pugi::xml_node node) {
        Rhythm r;
        std::string v = text(node.child("NoteValue"));
        static const std::map<std::string, int> values = {{"Whole", 1}, {"Half", 2}, {"Quarter", 4}, {"Eighth", 8},
                                                          {"16th", 16}, {"32nd", 32}, {"64th", 64}, {"128th", 128},
                                                          {"256th", 256}, {"DoubleWhole", 1}, {"Long", 1}};
        auto it = values.find(v);
        if (it != values.end()) r.duration = it->second;
        if (auto t = node.child("PrimaryTuplet")) {
            r.num = toInt(t.attribute("num").value(), 1);
            r.den = toInt(t.attribute("den").value(), 1);
        }
        if (auto d = node.child("AugmentationDot")) r.dots = std::clamp(toInt(d.attribute("count").value()), 0, 2);
        rhythmById_[node.attribute("id").value()] = r;
    }

    void build() {
        std::vector<std::string> ids;
        for (auto& id : trackOrder_)
            if (tracksById_.count(id)) ids.push_back(id);
        if (ids.empty())
            for (auto& [id, _] : tracksById_) ids.push_back(id);
        std::vector<int> staves;
        for (auto& id : ids) {
            s_.tracks.push_back(tracksById_[id].track);
            staves.push_back(trackStaves_[id]);
        }
        // Sound automations: an instrument change at a bar.
        for (auto& a : soundAutomations_) {
            auto& info = tracksById_[a.track];
            auto it = info.soundPrograms.find(a.sound);
            if (it != info.soundPrograms.end() && a.bar > 0) info.programAtBar[a.bar] = it->second;
        }
        // Each master bar lists a bar per staff, track after track ("-1"
        // skips the rest of a track).
        size_t nt = s_.tracks.size();
        for (size_t m = 0; m < barsOfMasterBar_.size() && m < s_.masterBars.size(); m++) {
            const auto& barIds = barsOfMasterBar_[m];
            size_t t = 0;
            int staff = 0;
            for (size_t k = 0; k < barIds.size() && t < nt; k++) {
                if (barIds[k] == "-1") {
                    t++;
                    staff = 0;
                    continue;
                }
                auto& st = s_.tracks[t].staves[size_t(staff)];
                Bar bar;
                fillBar(bar, barIds[k], st.percussion, ids[t]);
                if (st.bars.size() < m) st.bars.resize(m);
                st.bars.push_back(std::move(bar));
                if (staff == staves[t] - 1) {
                    t++;
                    staff = 0;
                } else {
                    staff++;
                }
            }
            // Staves the list missed get an empty bar, so bars line up.
            for (auto& tr : s_.tracks)
                for (auto& st : tr.staves)
                    if (st.bars.size() < m + 1) st.bars.resize(m + 1);
        }
        for (size_t t = 0; t < nt; t++) {
            auto& info = tracksById_[ids[t]];
            auto& st = s_.tracks[t].staves[0];
            for (auto& [bar, program] : info.programAtBar) {
                if (bar < int(st.bars.size()) && !st.bars[size_t(bar)].voices.empty() &&
                    !st.bars[size_t(bar)].voices[0].beats.empty())
                    st.bars[size_t(bar)].voices[0].beats[0].program = program;
            }
            // Lyrics given for the whole track go on the beats.
            bool beatLyrics = false;
            for (auto& b : st.bars)
                for (auto& v : b.voices)
                    for (auto& beat : v.beats) beatLyrics |= !beat.lyric.empty();
            if (!beatLyrics && !info.lyrics.empty() && s_.lyricsTrack < 0) {
                s_.lyricsTrack = int(t);
                s_.lyrics = info.lyrics;
            }
        }
        for (auto& t : s_.tracks)
            for (size_t si = 0; si < t.staves.size(); si++) fingerPitched(t.staves[si], si);
        // Trills name the pitch trilled to: as a fret on the note's string.
        if (!trillPitch_.empty())
            for (auto& t : s_.tracks)
                for (auto& st : t.staves)
                    for (auto& b : st.bars)
                        for (auto& v : b.voices)
                            for (auto& beat : v.beats)
                                for (auto& n : beat.notes) {
                                    auto tp = trillPitch_.find(n.srcId);
                                    if (tp == trillPitch_.end() || tp->second < 0 || st.percussion || n.string < 1) continue;
                                    int fret = tp->second - st.capo - st.StringPitch(n.string);
                                    n.trillFret = fret >= 0 && fret <= 40 ? fret : -1;
                                }
        for (auto& [bar, list] : tempos_)
            if (bar >= 0 && bar < int(s_.masterBars.size()))
                for (auto& tc : list) s_.masterBars[size_t(bar)].tempos.push_back(tc);
        if (!s_.masterBars.empty() && !s_.masterBars[0].tempos.empty()) {
            s_.tempo = s_.masterBars[0].tempos[0].bpm;
            s_.tempoLabel = s_.masterBars[0].tempos[0].text;
        }
    }

    // fingerPitched gives a staff with no strings (keyboards, voices) a
    // guitar's, so its notes have a string and fret like any other; the
    // pitches stay as written. Its tab isn't shown.
    void fingerPitched(Staff& st, size_t index) {
        if (st.percussion || !st.tuning.empty()) return;
        st.tuning = index == 0 ? std::vector<int>{64, 59, 55, 50, 45, 40} : std::vector<int>{43, 38, 33, 28, 23};
        st.showTab = false;
        int n = st.Strings();
        for (auto& bar : st.bars)
            for (auto& v : bar.voices)
                for (auto& beat : v.beats) {
                    std::vector<bool> used(size_t(n) + 1);
                    // Highest notes first, each on the highest free string it fits.
                    std::vector<std::pair<int, Note*>> byPitch;
                    for (auto& note : beat.notes) byPitch.push_back({pitchOf(note.srcId), &note});
                    std::sort(byPitch.begin(), byPitch.end(), [](auto& a, auto& b) { return a.first > b.first; });
                    for (auto& [pitch, note] : byPitch) {
                        if (pitch < 0) continue;
                        int best = -1;
                        for (int s = n; s >= 1; s--) {
                            int f = pitch - st.StringPitch(s);
                            if (!used[size_t(s)] && f >= 0 && f <= 24) {
                                best = s;
                                break;
                            }
                        }
                        if (best < 0) {  // out of range: the nearest string, any fret
                            best = pitch >= st.StringPitch(n) ? n : 1;
                        }
                        used[size_t(best)] = true;
                        note->string = best;
                        note->fret = pitch - st.StringPitch(best);
                    }
                }
    }

    int pitchOf(const std::string& noteId) const {
        if (auto p = pitch_.find(noteId); p != pitch_.end() && p->second >= 0) return p->second;
        auto o = octave_.find(noteId);
        auto t = tone_.find(noteId);
        if (o != octave_.end() && t != tone_.end()) return o->second * 12 + t->second;
        if (auto c = concert_.find(noteId); c != concert_.end()) return c->second;
        return -1;
    }

    // drumNote is the MIDI note a drum note plays: GP7 names one of the
    // track's articulations, GP6 an element and variation of its kit.
    int drumNote(const std::string& noteId, const std::string& trackId) {
        auto d = drums_.find(noteId);
        if (d == drums_.end()) return 38;
        const auto& arts = articulations_[trackId];
        if (d->second.articulation >= 0 && d->second.articulation < int(arts.size())) return arts[size_t(d->second.articulation)];
        static const int gp6[17][3] = {{35, 35, 35}, {38, 38, 37}, {56, 56, 56}, {56, 56, 56}, {56, 56, 56}, {43, 43, 43},
                                       {45, 45, 45}, {47, 47, 47}, {48, 48, 48}, {50, 50, 50}, {42, 46, 46}, {44, 44, 44},
                                       {57, 57, 57}, {49, 49, 49}, {55, 55, 55}, {51, 51, 59}, {52, 52, 52}};
        int e = d->second.element, v = d->second.variation;
        if (e >= 0 && e < 17) return gp6[e][v >= 0 && v < 3 ? v : 0];
        return 38;
    }

    void fillBar(Bar& bar, const std::string& barId, bool percussion, const std::string& trackId) {
        bar.srcId = barId;
        auto cl = clefOfBar_.find(barId);
        if (cl != clefOfBar_.end()) bar.clef = cl->second;
        auto vit = voicesOfBar_.find(barId);
        if (vit == voicesOfBar_.end()) return;
        const auto& chordNames = tracksById_[trackId].chordNames;
        for (auto& voiceId : vit->second) {
            // An empty slot keeps the voices after it in their places.
            if (voiceId == "-1") {
                bar.voices.emplace_back();
                continue;
            }
            Voice voice;
            auto bit = beatsOfVoice_.find(voiceId);
            if (bit != beatsOfVoice_.end()) {
                for (auto& beatId : bit->second) {
                    auto b = beatById_.find(beatId);
                    if (b == beatById_.end()) continue;
                    Beat beat = b->second;
                    auto r = rhythmById_.find(rhythmOfBeat_[beatId]);
                    if (r != rhythmById_.end()) {
                        beat.duration = r->second.duration;
                        beat.dots = r->second.dots;
                        beat.tupletNumerator = r->second.num;
                        beat.tupletDenominator = r->second.den;
                    }
                    auto ch = chordOfBeat_.find(beatId);
                    if (ch != chordOfBeat_.end()) {
                        auto nm = chordNames.find(ch->second);
                        if (nm != chordNames.end()) beat.chord = nm->second;
                    }
                    auto dyn = dynamicOfBeat_.find(beatId);
                    for (auto& noteId : notesOfBeat_[beatId]) {
                        auto n = noteById_.find(noteId);
                        if (n == noteById_.end()) continue;
                        Note note = n->second;
                        if (dyn != dynamicOfBeat_.end()) note.dynamic = dyn->second;
                        if (percussion) {
                            note.string = -1;
                            note.fret = drumNote(noteId, trackId);
                        }
                        beat.notes.push_back(note);
                        if (tapped_.count(noteId)) beat.tap = true;
                    }
                    voice.beats.push_back(std::move(beat));
                }
            }
            bar.voices.push_back(std::move(voice));
        }
        while (!bar.voices.empty() && bar.voices.back().beats.empty()) bar.voices.pop_back();
    }

    Score s_;
    std::vector<std::string> trackOrder_;
    std::map<std::string, TrackInfo> tracksById_;
    std::map<std::string, int> trackStaves_;
    struct SoundAutomation {
        std::string track;
        int bar;
        std::string sound;
    };
    std::vector<SoundAutomation> soundAutomations_;
    struct Drum {
        int articulation = -1, element = -1, variation = 0;
    };
    std::unordered_map<std::string, Drum> drums_;
    std::map<std::string, std::vector<int>> articulations_;
    std::vector<std::vector<std::string>> barsOfMasterBar_;
    std::unordered_map<std::string, std::vector<std::string>> voicesOfBar_, beatsOfVoice_, notesOfBeat_;
    std::unordered_map<std::string, Clef> clefOfBar_;
    std::unordered_map<std::string, Beat> beatById_;
    std::unordered_map<std::string, std::string> rhythmOfBeat_, chordOfBeat_;
    std::unordered_map<std::string, Dynamic> dynamicOfBeat_;
    std::unordered_map<std::string, Rhythm> rhythmById_;
    std::unordered_map<std::string, Note> noteById_;
    std::unordered_map<std::string, bool> tapped_;
    std::unordered_map<std::string, int> pitch_, octave_, tone_, concert_, trillPitch_;
    std::map<int, std::vector<TempoChange>> tempos_;
};

}  // namespace

Score ReadGpif(const std::string& xml) {
    Score s = Gpif().Parse(xml);
    Finish(s);
    return s;
}

namespace {

std::string gpxXml(const std::vector<uint8_t>& data) {
    if (data.size() < 4) throw FormatError("not a GPX file");
    std::vector<uint8_t> fs;
    if (std::memcmp(data.data(), "BCFZ", 4) == 0) {
        fs = decompressBcfz(data);  // starts with "BCFS"
        if (fs.size() >= 4) fs.erase(fs.begin(), fs.begin() + 4);
    } else if (std::memcmp(data.data(), "BCFS", 4) == 0) {
        fs.assign(data.begin() + 4, data.end());
    } else {
        throw FormatError("not a GPX file");
    }
    std::string xml = gpxFile(fs, "score.gpif");
    if (xml.empty()) throw FormatError("no score.gpif in the GPX file");
    return xml;
}

std::string gp7Xml(const std::vector<uint8_t>& data) {
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_mem(&zip, data.data(), data.size(), 0)) throw FormatError("not a zip file");
    std::string xml;
    mz_uint n = mz_zip_reader_get_num_files(&zip);
    for (mz_uint i = 0; i < n; i++) {
        char name[512];
        mz_zip_reader_get_filename(&zip, i, name, sizeof(name));
        std::string s = name;
        if (s == "score.gpif" || (s.size() > 11 && s.compare(s.size() - 11, 11, "/score.gpif") == 0)) {
            // A real score.gpif is a few MB; refuse a zip bomb.
            mz_zip_archive_file_stat stat{};
            if (mz_zip_reader_file_stat(&zip, i, &stat) && stat.m_uncomp_size > (64u << 20)) {
                mz_zip_reader_end(&zip);
                throw FormatError("score too large");
            }
            size_t size = 0;
            void* p = mz_zip_reader_extract_to_heap(&zip, i, &size, 0);
            if (p) {
                xml.assign(static_cast<const char*>(p), size);
                mz_free(p);
            }
            break;
        }
    }
    mz_zip_reader_end(&zip);
    if (xml.empty()) throw FormatError("no score.gpif in the file");
    return xml;
}

}  // namespace

std::string GpifXml(const std::vector<uint8_t>& data) {
    if (data.size() >= 4 && std::memcmp(data.data(), "PK\x03\x04", 4) == 0) return gp7Xml(data);
    return gpxXml(data);
}

Score ReadGpx(const std::vector<uint8_t>& data) { return ReadGpif(gpxXml(data)); }

Score ReadGp7(const std::vector<uint8_t>& data) { return ReadGpif(gp7Xml(data)); }

}  // namespace fw
