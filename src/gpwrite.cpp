#include "gpwrite.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>
#include <sstream>

#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include "miniz/miniz.h"
#include "notation.h"
#include "pugixml/pugixml.hpp"

namespace fw {

extern const char kDrumKit[];

namespace {

using pugi::xml_node;

std::string str(int v) { return std::to_string(v); }
std::string num(double v) {
    std::ostringstream o;
    o.precision(10);
    o << v;
    return o.str();
}

xml_node add(xml_node parent, const char* name, const std::string& text = {}) {
    xml_node n = parent.append_child(name);
    if (!text.empty()) n.text().set(text.c_str());
    return n;
}
xml_node addCData(xml_node parent, const char* name, const std::string& text) {
    xml_node n = parent.append_child(name);
    n.append_child(pugi::node_cdata).set_value(text.c_str());
    return n;
}
// A <Property name="…"><Tag>value</Tag></Property>, or <Enable/> without a value.
xml_node property(xml_node props, const char* name, const char* tag = "Enable", const std::string& value = {}) {
    xml_node p = props.append_child("Property");
    p.append_attribute("name") = name;
    xml_node v = p.append_child(tag);
    if (!value.empty()) v.text().set(value.c_str());
    return p;
}

void removeChildren(xml_node n, std::initializer_list<const char*> names) {
    for (const char* name : names)
        while (xml_node c = n.child(name)) n.remove_child(c);
}
void removeProperties(xml_node props, const std::set<std::string>& names) {
    for (xml_node p = props.child("Property"); p;) {
        xml_node next = p.next_sibling("Property");
        if (names.count(p.attribute("name").value())) props.remove_child(p);
        p = next;
    }
}

const char* noteValue(int d) {
    switch (d) {
    case 1: return "Whole";
    case 2: return "Half";
    case 4: return "Quarter";
    case 8: return "Eighth";
    case 16: return "16th";
    case 32: return "32nd";
    case 64: return "64th";
    case 128: return "128th";
    }
    return "Quarter";
}

const char* dynamicName(Dynamic d) {
    static const char* names[] = {"PPP", "PP", "P", "MP", "MF", "F", "FF", "FFF"};
    return names[int(d)];
}

const char* feelName(TripletFeel f) {
    switch (f) {
    case TripletFeel::Eighth: return "Triplet8th";
    case TripletFeel::Sixteenth: return "Triplet16th";
    case TripletFeel::Dotted8th: return "Dotted8th";
    case TripletFeel::Dotted16th: return "Dotted16th";
    case TripletFeel::Scottish8th: return "Scottish8th";
    case TripletFeel::Scottish16th: return "Scottish16th";
    default: return "NoTripletFeel";
    }
}

const char* fingerName(int f) {
    static const char* names[] = {"P", "I", "M", "A", "C"};
    return f >= 0 && f < 5 ? names[f] : nullptr;
}

// Keys for telling whether a beat or note has been edited since it was
// read: everything the model holds of it.
void noteKey(std::ostringstream& o, const Note& n) {
    o << n.string << ',' << n.fret << ',' << n.tieDestination << n.tieOrigin << n.dead << n.ghost << n.palmMute << n.letRing
      << n.hammerPullOrigin << n.hammerPullDestination << n.vibrato << n.staccato << int(n.accent) << int(n.dynamic)
      << int(n.slideOut) << int(n.slideIn) << int(n.harmonic) << ',' << n.harmonicFret << ',' << n.trillFret << '/' << n.trillSpeed << ','
      << n.leftFinger << ',' << n.rightFinger << ',' << int(n.spell) << ',' << n.srcId << ':';
    for (const auto& p : n.bend) o << p.offset << '/' << p.value << ' ';
    o << ';';
}
std::string noteKey(const Note& n) {
    std::ostringstream o;
    noteKey(o, n);
    return o.str();
}
std::string beatKey(const Beat& b) {
    std::ostringstream o;
    o << b.duration << ',' << b.dots << ',' << b.tupletNumerator << '/' << b.tupletDenominator << ',' << b.empty
      << int(b.grace) << b.tap << b.slap << b.pop << b.whammyVibrato << b.fadeIn << int(b.brush) << int(b.pick) << ','
      << b.tremoloPicking << ',' << b.text << '|' << b.chord << '|' << b.lyric << '|';
    for (const auto& p : b.whammy) o << p.offset << '/' << p.value << ' ';
    o << '[';
    for (const auto& n : b.notes) noteKey(o, n);
    return o.str();
}

// Bend and whammy shapes are written as Guitar Pro's four points.
struct Shape {
    double originOffset, originValue, middleOffset1, middleOffset2, middleValue, destOffset, destValue;
};
Shape shapeOf(const std::vector<BendPoint>& pts) {
    BendPoint o = pts.front(), d = pts.back(), m1, m2;
    if (pts.size() > 4) {
        // More points than Guitar Pro 7 keeps: the middle is the peak, from
        // the first point that reaches it to the last.
        size_t peak = 0;
        for (size_t i = 0; i < pts.size(); i++)
            if (std::abs(pts[i].value) > std::abs(pts[peak].value)) peak = i;
        size_t last = peak;
        while (last + 1 < pts.size() && pts[last + 1].value == pts[peak].value) last++;
        m1 = pts[peak];
        m2 = pts[last];
    } else if (pts.size() == 4) {
        m1 = pts[1];
        m2 = pts[2];
    } else if (pts.size() == 3) {
        m1 = m2 = pts[1];
    } else {
        m1 = m2 = {(o.offset + d.offset) / 2, (o.value + d.value) / 2};
    }
    auto off = [](int x) { return x / 60.0 * 100; };
    auto val = [](int x) { return x * 25.0; };
    // Guitar Pro 7 has one middle value: the biggest of the two.
    int middle = std::abs(m2.value) > std::abs(m1.value) ? m2.value : m1.value;
    return {off(o.offset), val(o.value), off(m1.offset), off(m2.offset), val(middle), off(d.offset), val(d.value)};
}

void pitch(xml_node props, const char* name, int p, int key, int prefer) {
    static const char* steps = "CDEFGAB";
    Spelling sp = Spell(p, key, prefer);
    xml_node prop = props.append_child("Property");
    prop.append_attribute("name") = name;
    xml_node pn = prop.append_child("Pitch");
    add(pn, "Step", std::string(1, steps[sp.step]));
    const char* acc = sp.alter == 1 ? "#" : sp.alter == -1 ? "b" : sp.alter == 2 ? "x" : sp.alter == -2 ? "bb" : "";
    xml_node a = pn.append_child("Accidental");
    if (*acc) a.text().set(acc);
    add(pn, "Octave", str(sp.octave + 1));
}

class Writer {
public:
    explicit Writer(const Score& s) : s_(s) {}

    std::string Run() {
        bool fromSource = s_.source && !s_.source->gpif.empty() &&
                          doc_.load_string(s_.source->gpif.c_str(), pugi::parse_default | pugi::parse_ws_pcdata_single);
        if (fromSource) fromSource = sourceMatches();
        if (!fromSource) {
            doc_.reset();
            skeleton();
        } else {
            // Look the originals up in a copy of their own: the sections
            // they're in are taken out of doc_.
            srcDoc_.load_string(s_.source->gpif.c_str(), pugi::parse_default | pugi::parse_ws_pcdata_single);
            indexSource();
        }
        root_ = doc_.child("GPIF");
        // Rewrite the music.
        for (const char* n : {"Bars", "Voices", "Beats", "Notes", "Rhythms"})
            while (xml_node c = root_.child(n)) root_.remove_child(c);
        xml_node after = root_.child("MasterBars");
        bars_ = after ? root_.insert_child_after("Bars", after) : root_.append_child("Bars");
        voices_ = root_.insert_child_after("Voices", bars_);
        beats_ = root_.insert_child_after("Beats", voices_);
        notes_ = root_.insert_child_after("Notes", beats_);
        rhythms_ = root_.insert_child_after("Rhythms", notes_);
        std::vector<std::vector<int>> barIds(s_.masterBars.size());
        for (const auto& t : s_.tracks)
            for (const auto& st : t.staves)
                for (size_t b = 0; b < s_.masterBars.size(); b++) barIds[b].push_back(bar(t, st, int(b)));
        // Each master bar lists its bars, track by track.
        size_t i = 0;
        for (xml_node mb : root_.child("MasterBars").children("MasterBar")) {
            if (i >= barIds.size()) break;
            std::string list;
            for (int id : barIds[i]) list += (list.empty() ? "" : " ") + str(id);
            xml_node b = mb.child("Bars");
            if (!b) b = mb.append_child("Bars");
            b.text().set(list.c_str());
            i++;
        }
        std::ostringstream out;
        doc_.save(out, "  ", pugi::format_default | pugi::format_no_declaration);
        return "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n" + out.str();
    }

private:
    // The source document fits the score if it has as many master bars
    // and bars per master bar as the score has staves.
    bool sourceMatches() {
        xml_node gpif = doc_.child("GPIF");
        // Guitar Pro 6's (.gpx) score.gpif differs from 7's in places, so
        // those are written afresh rather than patched into a .gp.
        std::string version = gpif.child_value("GPVersion");
        if (version.empty() || (version[0] != '7' && version[0] != '8')) return false;
        size_t staves = 0;
        for (const auto& t : s_.tracks) staves += t.staves.size();
        size_t n = 0;
        for (xml_node mb : gpif.child("MasterBars").children("MasterBar")) {
            std::istringstream in(mb.child_value("Bars"));
            size_t count = 0;
            std::string id;
            while (in >> id) count++;
            if (count != staves) return false;
            n++;
        }
        return n == s_.masterBars.size();
    }

    void indexSource() {
        xml_node gpif = srcDoc_.child("GPIF");
        for (xml_node n : gpif.child("Bars").children("Bar")) srcBars_[n.attribute("id").value()] = n;
        for (xml_node n : gpif.child("Beats").children("Beat")) srcBeats_[n.attribute("id").value()] = n;
        for (xml_node n : gpif.child("Notes").children("Note")) srcNotes_[n.attribute("id").value()] = n;
        if (s_.source->original) {
            for (const auto& t : s_.source->original->tracks)
                for (const auto& st : t.staves)
                    for (const auto& b : st.bars)
                        for (const auto& v : b.voices)
                            for (const auto& beat : v.beats) {
                                // Guitar Pro shares a beat or note between bars that
                                // repeat it, so an id can stand for several.
                                if (!beat.srcId.empty()) origBeats_[beat.srcId].insert(beatKey(beat));
                                for (const auto& n : beat.notes)
                                    if (!n.srcId.empty()) origNotes_[n.srcId].insert(noteKey(n));
                            }
        }
        // Drum tracks' articulations, to write drum notes added here.
        for (xml_node t : gpif.child("Tracks").children("Track")) {
            std::vector<std::pair<int, int>> arts;  // input/output MIDI per articulation index
            for (xml_node e : t.child("InstrumentSet").child("Elements").children("Element"))
                for (xml_node a : e.child("Articulations").children("Articulation"))
                    arts.push_back({std::atoi(a.child_value("InputMidiNumbers")), std::atoi(a.child_value("OutputMidiNumber"))});
            drumArts_[t.attribute("id").value()] = arts;
        }
    }

    // --- a new document, for GP3–5 scores ---
    void skeleton() {
        xml_node gpif = doc_.append_child("GPIF");
        // As Guitar Pro 7.6 writes it, so 7 opens it as well as 8.
        add(gpif, "GPVersion", "7.6.0");
        xml_node rev = add(gpif, "GPRevision", "12025");
        rev.append_attribute("required") = "12021";
        rev.append_attribute("recommended") = "12023";
        add(add(gpif, "Encoding"), "EncodingDescription", "GP7");
        xml_node sc = add(gpif, "Score");
        addCData(sc, "Title", s_.title);
        addCData(sc, "SubTitle", s_.subtitle);
        addCData(sc, "Artist", s_.artist);
        addCData(sc, "Album", s_.album);
        addCData(sc, "Words", s_.words);
        addCData(sc, "Music", s_.music);
        addCData(sc, "WordsAndMusic", s_.words == s_.music ? s_.words : "");
        addCData(sc, "Copyright", s_.copyright);
        addCData(sc, "Tabber", s_.tab);
        addCData(sc, "Instructions", s_.instructions);
        addCData(sc, "Notices", s_.notices);
        for (const char* n : {"FirstPageHeader", "FirstPageFooter", "PageHeader", "PageFooter"}) addCData(sc, n, "");
        add(sc, "ScoreSystemsDefaultLayout", "4");
        add(sc, "ScoreSystemsLayout", "");
        add(sc, "ScoreZoomPolicy", "Value");
        add(sc, "ScoreZoom", "1");
        add(sc, "MultiVoice", "0");

        xml_node mt = add(gpif, "MasterTrack");
        std::string ids;
        for (size_t t = 0; t < s_.tracks.size(); t++) ids += (t ? " " : "") + str(int(t));
        add(mt, "Tracks", ids);
        xml_node autos = add(mt, "Automations");
        bool first = s_.masterBars.empty() || s_.masterBars[0].tempos.empty() || s_.masterBars[0].tempos[0].ratio > 0;
        if (first) tempoAutomation(autos, 0, 0, s_.tempo, s_.tempoLabel);
        for (const auto& mb : s_.masterBars)
            for (const auto& tc : mb.tempos) tempoAutomation(autos, mb.index, tc.ratio, tc.bpm, tc.text, tc.linear, !tc.hidden);
        add(gpif, "AudioTracks");
        xml_node tracks = add(gpif, "Tracks");
        for (const auto& t : s_.tracks) track(tracks, t);
        xml_node mbs = add(gpif, "MasterBars");
        for (const auto& mb : s_.masterBars) masterBar(mbs, mb);
    }

    // visible is false for a tempo change that's played but not written
    // (the beat map of a recording, a MIDI performance's own timing).
    void tempoAutomation(xml_node autos, int bar, double ratio, double bpm, const std::string& text, bool linear = false,
                         bool visible = true) {
        xml_node a = add(autos, "Automation");
        add(a, "Type", "Tempo");
        add(a, "Linear", linear ? "true" : "false");
        add(a, "Bar", str(bar));
        add(a, "Position", num(ratio));
        add(a, "Visible", visible ? "true" : "false");
        add(a, "Value", num(bpm) + " 2");
        if (!text.empty()) add(a, "Text", text);
    }

    void track(xml_node parent, const Track& t) {
        xml_node n = add(parent, "Track");
        n.append_attribute("id") = t.index;
        addCData(n, "Name", t.name);
        addCData(n, "ShortName", t.shortName);
        add(n, "Color", str(int(t.color >> 16 & 255)) + " " + str(int(t.color >> 8 & 255)) + " " + str(int(t.color & 255)));
        add(n, "SystemsDefautLayout", "3");
        add(n, "SystemsLayout", "1");
        add(n, "AutoBrush");
        add(n, "PalmMute", "0");
        add(n, "PlayingStyle", t.program >= 24 && t.program <= 31 ? "StringedPick" : "Default");
        add(n, "UseOneChannelPerString");
        add(n, "IconId", t.Percussion() ? "18" : t.program >= 32 && t.program <= 39 ? "4" : "1");
        if (t.Percussion()) {
            pugi::xml_document kit;
            if (kit.load_string(kDrumKit)) n.append_copy(kit.first_child());
        } else {
            xml_node is = add(n, "InstrumentSet");
            add(is, "Name", t.program >= 32 && t.program <= 39 ? "Electric Bass" : "Electric Guitar");
            add(is, "Type", t.program >= 32 && t.program <= 39 ? "electricBass" : "electricGuitar");
            add(is, "LineCount", "5");
            xml_node el = add(add(is, "Elements"), "Element");
            add(el, "Name", "Pitched");
            add(el, "Type", "pitched");
            add(el, "SoundbankName", "");
            xml_node art = add(add(el, "Articulations"), "Articulation");
            add(art, "Name", "");
            add(art, "StaffLine", "0");
            add(art, "Noteheads", "noteheadBlack noteheadHalf noteheadWhole");
            add(art, "TechniquePlacement", "outside");
            add(art, "TechniqueSymbol", "");
            add(art, "InputMidiNumbers", "");
            add(art, "OutputRSESound", "");
            add(art, "OutputMidiNumber", "0");
        }
        int tr = t.staves.empty() ? 0 : t.staves[0].transpose;
        int oct = int(std::floor(tr / 12.0));
        xml_node tp = add(n, "Transpose");
        add(tp, "Chromatic", str(tr - oct * 12));
        add(tp, "Octave", str(oct));
        xml_node strip = add(add(n, "RSE"), "ChannelStrip");
        strip.append_attribute("version") = "E56";
        add(strip, "Parameters",
            "0.5 0.5 0.5 0.5 0.5 0.5 0.5 0.5 0.5 1 0.5 " + num(t.balance / 16.0) + " " + num(t.volume / 16.0) + " 0.5 0.5 0.5");
        add(n, "ForcedSound", "-1");
        xml_node mc = add(n, "MidiConnection");
        add(mc, "Port", str(t.port));
        add(mc, "PrimaryChannel", str(t.Percussion() ? 9 : t.channel));
        add(mc, "SecondaryChannel", str(t.Percussion() ? 9 : t.channel + 1 == 9 ? 10 : t.channel + 1));
        add(mc, "ForeOneChannelPerString", "false");
        add(n, "PlaybackState", t.solo ? "Solo" : t.mute ? "Mute" : "Default");
        add(n, "AudioEngineState", "MIDI");
        xml_node staves = add(n, "Staves");
        for (const auto& st : t.staves) staff(staves, t, st);
        // Sounds: the track's, and any instrument changes.
        xml_node sounds = add(n, "Sounds");
        xml_node autos = add(n, "Automations");
        std::set<int> programs;
        auto sound = [&](int program, int bar, double ratio) {
            std::string name = "Midi_" + str(program), path = "Midi/" + str(program);
            if (!programs.count(program)) {
                programs.insert(program);
                xml_node so = add(sounds, "Sound");
                addCData(so, "Name", name);
                addCData(so, "Label", name);
                addCData(so, "Path", path);
                addCData(so, "Role", "Factory");
                xml_node midi = add(so, "MIDI");
                add(midi, "LSB", "0");
                add(midi, "MSB", str(t.bank));
                add(midi, "Program", str(program));
            }
            xml_node a = add(autos, "Automation");
            add(a, "Type", "Sound");
            add(a, "Linear", "false");
            add(a, "Bar", str(bar));
            add(a, "Position", num(ratio));
            add(a, "Visible", "true");
            addCData(a, "Value", path + ";" + name + ";Factory");
        };
        sound(t.program, 0, 0);
        if (!t.staves.empty())
            for (size_t b = 0; b < t.staves[0].bars.size(); b++)
                for (const auto& v : t.staves[0].bars[b].voices)
                    for (const auto& beat : v.beats)
                        if (beat.program >= 0 && !(b == 0 && beat.start == 0))
                            sound(beat.program, int(b), double(beat.start) / s_.masterBars[b].Duration());
    }

    void staff(xml_node parent, const Track& t, const Staff& st) {
        xml_node props = add(add(parent, "Staff"), "Properties");
        property(props, "CapoFret", "Fret", str(st.capo));
        property(props, "FretCount", "Number", "24");
        property(props, "PartialCapoFret", "Fret", "0");
        std::vector<int> tuning = st.tuning;
        if (st.percussion && tuning.empty()) tuning.assign(6, 0);
        if (!tuning.empty()) {
            property(props, "PartialCapoStringFlags", "Bitset", std::string(tuning.size(), '0'));
            xml_node tp = props.append_child("Property");
            tp.append_attribute("name") = "Tuning";
            std::string pitches;
            for (auto it = tuning.rbegin(); it != tuning.rend(); ++it) pitches += (pitches.empty() ? "" : " ") + str(*it);
            add(tp, "Pitches", pitches);
            bool bass = t.program >= 32 && t.program <= 39;
            add(tp, "Instrument", st.percussion ? "Undefined" : bass ? "Bass" : "Guitar");
            addCData(tp, "Label", "");
            add(tp, "LabelVisible", "false");
        }
        // Chord diagrams, given ids by position.
        xml_node dc = props.append_child("Property");
        dc.append_attribute("name") = "DiagramCollection";
        xml_node items = add(dc, "Items");
        for (size_t i = 0; i < st.chords.size(); i++) {
            const Chord& c = st.chords[i];
            xml_node it = add(items, "Item");
            it.append_attribute("id") = int(i);
            it.append_attribute("name") = c.name.c_str();
            if (c.frets.empty()) continue;
            xml_node d = add(it, "Diagram");
            d.append_attribute("stringCount") = int(c.frets.size());
            d.append_attribute("fretCount") = 5;
            d.append_attribute("baseFret") = std::max(0, c.firstFret - 1);
            std::string bars;
            for (size_t k = 0; k < c.frets.size(); k++) bars += k ? " 1" : "1";
            d.append_attribute("barStates") = bars.c_str();
            for (size_t k = 0; k < c.frets.size(); k++) {
                if (c.frets[k] < 0) continue;
                xml_node f = add(d, "Fret");
                f.append_attribute("string") = int(c.frets.size() - 1 - k);
                f.append_attribute("fret") = c.frets[k] - std::max(1, c.firstFret) + 1;
            }
        }
    }

    void masterBar(xml_node parent, const MasterBar& mb) {
        xml_node n = add(parent, "MasterBar");
        xml_node key = add(n, "Key");
        add(key, "AccidentalCount", str(mb.keySignature));
        add(key, "Mode", mb.minor ? "Minor" : "Major");
        add(key, "Sharps", "Sharps");
        add(n, "Time", str(mb.numerator) + "/" + str(mb.denominator));
        if (mb.freeTime) add(n, "FreeTime");
        add(n, "Bars");
        if (mb.doubleBar) add(n, "DoubleBar");
        if (mb.hasSection) {
            xml_node sec = add(n, "Section");
            addCData(sec, "Letter", mb.sectionLetter);
            addCData(sec, "Text", mb.section);
        }
        if (mb.repeatStart || mb.repeatCount > 0) {
            xml_node r = add(n, "Repeat");
            r.append_attribute("start") = mb.repeatStart ? "true" : "false";
            r.append_attribute("end") = mb.repeatCount > 0 ? "true" : "false";
            if (mb.repeatCount > 0) r.append_attribute("count") = mb.repeatCount;
        }
        if (mb.alternateEndings) {
            std::string e;
            for (int b = 0; b < 31; b++)
                if (mb.alternateEndings & (1 << b)) e += (e.empty() ? "" : " ") + str(b + 1);
            add(n, "AlternateEndings", e);
        }
        if (mb.tripletFeel != TripletFeel::None) add(n, "TripletFeel", feelName(mb.tripletFeel));
        if (!mb.directions.empty()) {
            xml_node d = add(n, "Directions");
            for (Direction dir : mb.directions) add(d, IsJump(dir) ? "Jump" : "Target", DirectionName(dir));
        }
        if (mb.fermata) {
            xml_node f = add(add(n, "Fermatas"), "Fermata");
            add(f, "Type", "Medium");
            add(f, "Length", "0.5");
            add(f, "Offset", "0/1");
        }
    }

    // --- the music ---
    int bar(const Track& t, const Staff& st, int b) {
        const Bar& bar = st.bars[size_t(b)];
        int id = nextBar_++;
        xml_node n;
        auto src = srcBars_.find(bar.srcId);
        if (src != srcBars_.end()) {
            n = bars_.append_copy(src->second);
            removeChildren(n, {"Voices"});
            n.prepend_child("Voices");
        } else {
            n = bars_.append_child("Bar");
            n.append_child("Voices");
            add(n, "Clef", st.percussion ? "Neutral" : bar.clef == Clef::Bass ? "F4" : "G2");
        }
        n.remove_attribute("id");
        n.prepend_attribute("id") = id;
        // Voices keep their slots; an empty one is -1.
        std::vector<std::string> slot(4, "-1");
        for (size_t v = 0; v < bar.voices.size() && v < 4; v++) {
            const Voice& voice = bar.voices[v];
            bool real = false;
            for (const auto& beat : voice.beats) real |= !beat.empty;
            if (!real) continue;
            int vid = nextVoice_++;
            xml_node vn = voices_.append_child("Voice");
            vn.append_attribute("id") = vid;
            std::string ids;
            for (const auto& beat : voice.beats) {
                if (beat.empty) continue;
                ids += (ids.empty() ? "" : " ") + str(this->beat(t, st, b, beat));
            }
            add(vn, "Beats", ids);
            slot[v] = str(vid);
        }
        std::string slots = slot[0] + " " + slot[1] + " " + slot[2] + " " + slot[3];
        n.child("Voices").text().set(slots.c_str());
        return id;
    }

    int rhythm(const Beat& b) {
        std::string key = str(b.duration) + "_" + str(b.dots) + "_" + str(b.tupletNumerator) + "_" + str(b.tupletDenominator);
        auto it = rhythmIds_.find(key);
        if (it != rhythmIds_.end()) return it->second;
        int id = int(rhythmIds_.size());
        rhythmIds_[key] = id;
        xml_node r = rhythms_.append_child("Rhythm");
        r.append_attribute("id") = id;
        add(r, "NoteValue", noteValue(b.duration));
        if (b.dots > 0) add(r, "AugmentationDot").append_attribute("count") = b.dots;
        if (b.tupletNumerator > 1 && b.tupletNumerator != b.tupletDenominator) {
            xml_node tp = add(r, "PrimaryTuplet");
            tp.append_attribute("num") = b.tupletNumerator;
            tp.append_attribute("den") = b.tupletDenominator;
        }
        return id;
    }

    int beat(const Track& t, const Staff& st, int bar, const Beat& b) {
        int id = nextBeat_++;
        auto src = srcBeats_.find(b.srcId);
        bool have = src != srcBeats_.end();
        auto orig = origBeats_.find(b.srcId);
        bool unchanged = have && orig != origBeats_.end() && orig->second.count(beatKey(b));
        xml_node n;
        if (have) {
            n = beats_.append_copy(src->second);
            n.remove_attribute("id");
            n.prepend_attribute("id") = id;
            if (!unchanged) {
                bool grace = n.child("GraceNotes");
                if (b.grace == Grace::None) removeChildren(n, {"GraceNotes"});
                else if (grace) n.child("GraceNotes").text().set(b.grace == Grace::OnBeat ? "OnBeat" : "BeforeBeat");
                else n.prepend_child("GraceNotes").text().set(b.grace == Grace::OnBeat ? "OnBeat" : "BeforeBeat");
            }
        } else {
            n = beats_.append_child("Beat");
            n.append_attribute("id") = id;
            if (b.grace != Grace::None) add(n, "GraceNotes", b.grace == Grace::OnBeat ? "OnBeat" : "BeforeBeat");
            fresh(n, t, st, b);
        }
        // The rhythm and notes go where the original had them.
        xml_node r = n.child("Rhythm");
        if (!r) r = n.child("Dynamic") ? n.insert_child_after("Rhythm", n.child("Dynamic")) : n.prepend_child("Rhythm");
        r.remove_attribute("ref");
        r.append_attribute("ref") = rhythm(b);
        std::string ids;
        for (const auto& note : b.notes) ids += (ids.empty() ? "" : " ") + str(this->note(t, st, bar, b, note));
        xml_node notes = n.child("Notes");
        if (ids.empty()) {
            if (notes) n.remove_child(notes);
        } else {
            if (!notes) notes = n.insert_child_after("Notes", r);
            notes.text().set(ids.c_str());
        }
        return id;
    }

    // What a beat new to the document holds besides its rhythm and notes.
    void fresh(xml_node n, const Track& t, const Staff& st, const Beat& b) {
        Dynamic dyn = b.notes.empty() ? Dynamic::F : b.notes.front().dynamic;
        add(n, "Dynamic", dynamicName(dyn));
        if (b.fadeIn) add(n, "Fadding", "FadeIn");
        if (b.tremoloPicking) add(n, "Tremolo", b.tremoloPicking <= 8 ? "1/2" : b.tremoloPicking <= 16 ? "1/4" : "1/8");
        if (!b.chord.empty())
            for (size_t i = 0; i < st.chords.size(); i++)
                if (st.chords[i].name == b.chord) {
                    add(n, "Chord", str(int(i)));
                    break;
                }
        if (!b.text.empty()) addCData(n, "FreeText", b.text);
        if (!b.whammy.empty()) {
            Shape sh = shapeOf(b.whammy);
            xml_node w = add(n, "Whammy");
            w.append_attribute("destinationOffset") = num(sh.destOffset).c_str();
            w.append_attribute("destinationValue") = num(sh.destValue).c_str();
            w.append_attribute("middleOffset1") = num(sh.middleOffset1).c_str();
            w.append_attribute("middleOffset2") = num(sh.middleOffset2).c_str();
            w.append_attribute("middleValue") = num(sh.middleValue).c_str();
            w.append_attribute("originOffset") = num(sh.originOffset).c_str();
            w.append_attribute("originValue") = num(sh.originValue).c_str();
        }
        xml_node props = add(n, "Properties");
        if (b.brush != Stroke::None) property(props, "Brush", "Direction", b.brush == Stroke::Up ? "Up" : "Down");
        if (b.pick != Stroke::None) property(props, "PickStroke", "Direction", b.pick == Stroke::Up ? "Up" : "Down");
        if (b.slap) property(props, "Slapped");
        if (b.pop) property(props, "Popped");
        if (b.whammyVibrato) property(props, "VibratoWTremBar", "Strength", "Slight");
        if (!b.lyric.empty()) addCData(add(n, "Lyrics"), "Line", b.lyric);
        (void)t;
    }

    int note(const Track& t, const Staff& st, int bar, const Beat& b, const Note& note) {
        int id = nextNote_++;
        auto src = srcNotes_.find(note.srcId);
        bool have = src != srcNotes_.end();
        auto orig = origNotes_.find(note.srcId);
        bool unchanged = have && orig != origNotes_.end() && orig->second.count(noteKey(note));
        xml_node n;
        if (have) {
            n = notes_.append_copy(src->second);
            n.remove_attribute("id");
            n.prepend_attribute("id") = id;
            if (unchanged) return id;
            removeChildren(n, {"Tie", "Vibrato", "LetRing", "AntiAccent", "Accent", "Trill", "LeftFingering", "RightFingering"});
            xml_node props = n.child("Properties");
            if (!props) props = n.append_child("Properties");
            removeProperties(props, {"String", "Fret", "Midi", "ConcertPitch", "TransposedPitch", "HarmonicType", "HarmonicFret",
                                     "Muted", "PalmMuted", "Bended", "BendOriginValue", "BendOriginOffset", "BendMiddleValue",
                                     "BendMiddleOffset1", "BendMiddleOffset2", "BendDestinationValue", "BendDestinationOffset",
                                     "HopoOrigin", "HopoDestination", "Slide", "Tapped"});
            writeNote(n, props, t, st, bar, b, note, false);
        } else {
            n = notes_.append_child("Note");
            n.append_attribute("id") = id;
            xml_node props = n.append_child("Properties");
            writeNote(n, props, t, st, bar, b, note, true);
        }
        return id;
    }

    void writeNote(xml_node n, xml_node props, const Track& t, const Staff& st, int bar, const Beat& b, const Note& note,
                   bool isNew) {
        if (note.ghost) add(n, "AntiAccent", "normal");
        if (note.letRing) add(n, "LetRing");
        if (note.trillFret >= 0) {
            add(n, "Trill", str(note.trillFret + st.capo + st.StringPitch(note.string)));  // a pitch
            // Its speed, as Guitar Pro keeps it: a trilled note's length at
            // 480 ticks a quarter.
            xml_node xs = n.child("XProperties");
            if (!xs) xs = n.append_child("XProperties");
            for (xml_node x = xs.child("XProperty"); x;) {
                xml_node next = x.next_sibling("XProperty");
                if (std::string(x.attribute("id").value()) == "688062467") xs.remove_child(x);
                x = next;
            }
            xml_node x = xs.append_child("XProperty");
            x.append_attribute("id") = "688062467";
            add(x, "Int", str(1920 / std::max(1, note.trillSpeed ? note.trillSpeed : 16)));
        }
        int accent = (note.staccato ? 1 : 0) | (note.accent == Accent::Normal ? 8 : note.accent == Accent::Heavy ? 4 : 0);
        if (accent) add(n, "Accent", str(accent));
        if (note.tieOrigin || note.tieDestination) {
            xml_node tie = add(n, "Tie");
            tie.append_attribute("origin") = note.tieOrigin ? "true" : "false";
            tie.append_attribute("destination") = note.tieDestination ? "true" : "false";
        }
        if (note.vibrato) add(n, "Vibrato", "Slight");
        if (const char* f = fingerName(note.leftFinger)) add(n, "LeftFingering", f);
        if (const char* f = fingerName(note.rightFinger)) add(n, "RightFingering", f);
        const int key = s_.masterBars[size_t(bar)].keySignature;
        if (st.percussion) {
            if (isNew) add(n, "InstrumentArticulation", str(drumArticulation(t, note.fret)));
            xml_node p = props.append_child("Property");
            p.append_attribute("name") = "ConcertPitch";
            xml_node pn = p.append_child("Pitch");
            add(pn, "Step", "C");
            pn.append_child("Accidental");
            add(pn, "Octave", "-1");
            property(props, "Midi", "Number", str(note.fret));
            return;
        }
        if (isNew) add(n, "InstrumentArticulation", "0");
        int sounding = st.StringPitch(note.string) + note.fret;
        pitch(props, "ConcertPitch", sounding + st.capo, key, note.spell);
        pitch(props, "TransposedPitch", WrittenPitch(st, sounding + st.capo), key, note.spell);
        property(props, "String", "String", str(note.string - 1));
        property(props, "Fret", "Fret", str(note.fret));
        property(props, "Midi", "Number", str(sounding));
        if (b.tap) property(props, "Tapped");
        if (note.harmonic != Harmonic::None) {
            static const char* names[] = {"", "Natural", "Artificial", "Tap", "Pinch", "Semi", "Feedback"};
            property(props, "HarmonicType", "HType", names[int(note.harmonic)]);
            if (note.harmonicFret != 0) property(props, "HarmonicFret", "HFret", num(note.harmonicFret));
        }
        if (note.dead) property(props, "Muted");
        if (note.palmMute) property(props, "PalmMuted");
        if (note.HasBend()) {
            Shape sh = shapeOf(note.bend);
            property(props, "Bended");
            property(props, "BendDestinationOffset", "Float", num(sh.destOffset));
            property(props, "BendDestinationValue", "Float", num(sh.destValue));
            property(props, "BendMiddleOffset1", "Float", num(sh.middleOffset1));
            property(props, "BendMiddleOffset2", "Float", num(sh.middleOffset2));
            property(props, "BendMiddleValue", "Float", num(sh.middleValue));
            property(props, "BendOriginOffset", "Float", num(sh.originOffset));
            property(props, "BendOriginValue", "Float", num(sh.originValue));
        }
        if (note.hammerPullOrigin) property(props, "HopoOrigin");
        if (note.hammerPullDestination) property(props, "HopoDestination");
        int slide = 0;
        switch (note.slideOut) {
        case Slide::Shift: slide |= 1; break;
        case Slide::Legato: slide |= 2; break;
        case Slide::OutDown: slide |= 4; break;
        case Slide::OutUp: slide |= 8; break;
        case Slide::PickDown: slide |= 64; break;
        case Slide::PickUp: slide |= 128; break;
        default: break;
        }
        if (note.slideIn == Slide::IntoFromBelow) slide |= 16;
        if (note.slideIn == Slide::IntoFromAbove) slide |= 32;
        if (slide) property(props, "Slide", "Flags", str(slide));
    }

    int drumArticulation(const Track& t, int midi) {
        auto it = drumArts_.find(t.srcId);
        if (it == drumArts_.end()) {
            // A track written here gets the embedded kit.
            if (kitArts_.empty()) {
                pugi::xml_document kit;
                kit.load_string(kDrumKit);
                for (xml_node e : kit.first_child().child("Elements").children("Element"))
                    for (xml_node a : e.child("Articulations").children("Articulation"))
                        kitArts_.push_back({std::atoi(a.child_value("InputMidiNumbers")), std::atoi(a.child_value("OutputMidiNumber"))});
            }
            return matchArt(kitArts_, midi);
        }
        return matchArt(it->second, midi);
    }
    static int matchArt(const std::vector<std::pair<int, int>>& arts, int midi) {
        for (size_t i = 0; i < arts.size(); i++)
            if (arts[i].second == midi && arts[i].first == midi) return int(i);
        for (size_t i = 0; i < arts.size(); i++)
            if (arts[i].second == midi) return int(i);
        for (size_t i = 0; i < arts.size(); i++)
            if (arts[i].first == midi) return int(i);
        return 0;
    }

    const Score& s_;
    pugi::xml_document doc_, srcDoc_;
    xml_node root_, bars_, voices_, beats_, notes_, rhythms_;
    std::map<std::string, xml_node> srcBars_, srcBeats_, srcNotes_;
    std::map<std::string, std::set<std::string>> origBeats_, origNotes_;
    std::map<std::string, std::vector<std::pair<int, int>>> drumArts_;
    std::vector<std::pair<int, int>> kitArts_;
    std::map<std::string, int> rhythmIds_;
    int nextBar_ = 0, nextVoice_ = 0, nextBeat_ = 0, nextNote_ = 0;
};

// Guitar Pro's small binary files: which tracks show what.
std::vector<uint8_t> partConfiguration(const Score& s) {
    std::vector<uint8_t> out;
    auto i32 = [&](uint32_t v) {
        for (int k = 3; k >= 0; k--) out.push_back(uint8_t(v >> (k * 8)));
    };
    auto flags = [](const Track& t) {
        const Staff& st = t.Main();
        return uint8_t((st.showStandard ? 1 : 0) | (st.showTab ? 2 : 0));
    };
    i32(uint32_t(s.tracks.size() + 1));
    out.push_back(0);
    i32(uint32_t(s.tracks.size()));
    for (const auto& t : s.tracks) out.push_back(flags(t));
    for (const auto& t : s.tracks) {
        out.push_back(0);
        i32(1);
        out.push_back(flags(t));
    }
    i32(1);
    return out;
}

// ZipOut writes a plain zip: every entry deflated, its sizes and CRC in
// its local header (no data descriptors), which readers that walk the
// local headers in order, as Guitar Pro's and alphaTab's do, need.
class ZipOut {
public:
    void Add(const std::string& name, const uint8_t* data, size_t size) {
        Entry e;
        e.name = name;
        e.crc = uint32_t(mz_crc32(MZ_CRC32_INIT, data, size));
        e.size = uint32_t(size);
        size_t packed = 0;
        int flags = int(tdefl_create_comp_flags_from_zip_params(MZ_DEFAULT_LEVEL, -MZ_DEFAULT_WINDOW_BITS, MZ_DEFAULT_STRATEGY));
        void* deflated = tdefl_compress_mem_to_heap(data, size, &packed, flags);
        e.offset = uint32_t(buf_.size());
        e.packed = uint32_t(packed);
        header(e, false);
        buf_.insert(buf_.end(), static_cast<uint8_t*>(deflated), static_cast<uint8_t*>(deflated) + packed);
        mz_free(deflated);
        entries_.push_back(e);
    }
    std::vector<uint8_t> Finish() {
        uint32_t dir = uint32_t(buf_.size());
        for (const auto& e : entries_) header(e, true);
        uint32_t dirSize = uint32_t(buf_.size()) - dir;
        u32(0x06054b50);
        u16(0), u16(0);
        u16(uint16_t(entries_.size())), u16(uint16_t(entries_.size()));
        u32(dirSize), u32(dir);
        u16(0);
        return std::move(buf_);
    }

private:
    struct Entry {
        std::string name;
        uint32_t crc = 0, size = 0, packed = 0, offset = 0;
    };
    void u16(uint16_t v) { buf_.push_back(uint8_t(v)), buf_.push_back(uint8_t(v >> 8)); }
    void u32(uint32_t v) { u16(uint16_t(v)), u16(uint16_t(v >> 16)); }
    // header writes a local header, or the central directory's entry.
    void header(const Entry& e, bool central) {
        u32(central ? 0x02014b50 : 0x04034b50);
        if (central) u16(20);  // made by
        u16(20);                // needed to extract
        u16(0x0800);            // UTF-8 names
        u16(8);                 // deflated
        u16(0), u16(0x21);      // time, date: 1980-01-01
        u32(e.crc), u32(e.packed), u32(e.size);
        u16(uint16_t(e.name.size()));
        u16(0);  // extra
        if (central) {
            u16(0), u16(0), u16(0);  // comment, disk, internal attributes
            u32(0);                  // external attributes
            u32(e.offset);
        }
        buf_.insert(buf_.end(), e.name.begin(), e.name.end());
    }
    std::vector<uint8_t> buf_;
    std::vector<Entry> entries_;
};

std::vector<uint8_t> layoutConfiguration(const Score& s) {
    std::vector<uint8_t> out = {0, 0, 0, 4, 0, 0};
    for (size_t i = 0; i < s.tracks.size(); i++) out.push_back(255);
    for (size_t i = 0; i < s.tracks.size(); i++) out.push_back(255);
    return out;
}

}  // namespace

std::string WriteGpif(const Score& s) { return Writer(s).Run(); }

std::vector<uint8_t> WriteGp(const Score& s, const std::vector<uint8_t>* original) {
    std::string gpif = WriteGpif(s);
    ZipOut out;
    std::set<std::string> written;
    auto put = [&](const std::string& name, const void* data, size_t size) {
        out.Add(name, static_cast<const uint8_t*>(data), size);
        written.insert(name);
    };
    put("VERSION", "7.0", 3);
    put("Content/score.gpif", gpif.data(), gpif.size());
    bool carried = false;
    if (original && original->size() > 4 && std::memcmp(original->data(), "PK", 2) == 0) {
        mz_zip_archive in;
        std::memset(&in, 0, sizeof(in));
        if (mz_zip_reader_init_mem(&in, original->data(), original->size(), 0)) {
            carried = true;
            for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&in); i++) {
                mz_zip_archive_file_stat st;
                if (!mz_zip_reader_file_stat(&in, i, &st) || st.m_is_directory) continue;
                if (written.count(st.m_filename)) continue;
                size_t size = 0;
                void* data = mz_zip_reader_extract_to_heap(&in, i, &size, 0);
                if (data) {
                    put(st.m_filename, data, size);
                    mz_free(data);
                }
            }
            mz_zip_reader_end(&in);
        }
    }
    if (!carried) {
        auto part = partConfiguration(s);
        auto layout = layoutConfiguration(s);
        const uint8_t sheet[4] = {0, 0, 0, 0};
        put("Content/BinaryStylesheet", sheet, sizeof(sheet));
        put("Content/PartConfiguration", part.data(), part.size());
        put("Content/LayoutConfiguration", layout.data(), layout.size());
    }
    return out.Finish();
}

}  // namespace fw
