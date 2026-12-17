// The reference side of tools/dump: the same line format, from alphaTab.
//   node tools/ref/dump.mjs <file>...
// Needs @coderline/alphatab (npm install in tools/ref, or NODE_PATH).
import * as alphaTab from '@coderline/alphatab';
import { readFileSync } from 'node:fs';

const settings = new alphaTab.Settings();
const out = [];
for (const file of process.argv.slice(2)) {
  out.push(`F ${file}`);
  let s;
  try {
    s = alphaTab.importer.ScoreLoader.loadScoreFromBytes(new Uint8Array(readFileSync(file)), settings);
  } catch (e) {
    out.push(`E ${e.message}`);
    continue;
  }
  out.push(`S ${s.title}|${s.artist}`);
  try {
    const gen = new alphaTab.midi.MidiFileGenerator(s, settings, new alphaTab.midi.AlphaSynthMidiFileHandler(new alphaTab.midi.MidiFile()));
    gen.generate();
    out.push(`P ${gen.tickLookup.masterBars.map((m) => m.masterBar.index).join(' ')}`);
  } catch (e) {
    out.push(`P error ${e.message}`);
  }
  for (const mb of s.masterBars) {
    const dirs = mb.directions ? [...mb.directions].sort((a, b) => a - b) : [];
    const ks = s.tracks.length ? s.tracks[0].staves[0].bars[mb.index].keySignature : 0;
    const kt = s.tracks.length ? s.tracks[0].staves[0].bars[mb.index].keySignatureType : 0;
    // alphaTab: 0 none, 1 16th, 2 8th, 3 dotted16, 4 dotted8, 5 scottish16, 6 scottish8
    const tf = [0, 2, 1, 4, 3, 6, 5][mb.tripletFeel] ?? 0;
    let line = `M ${mb.index} ${mb.timeSignatureNumerator}/${mb.timeSignatureDenominator} rs${mb.isRepeatStart ? 1 : 0} rc${mb.repeatCount} ae${mb.alternateEndings} ks${ks}${kt === 1 ? 'm' : ''} tf${tf}`;
    for (const d of dirs) line += ` d${d}`;
    out.push(line);
  }
  for (const t of s.tracks) {
    const st0 = t.staves[0];
    out.push(`T ${t.index} ${t.name.trimEnd()} st${t.staves.length} ${st0.isPercussion ? '' : st0.tuning.join(' ')} capo${st0.capo}`.replace('  ', ' '));
    t.staves.forEach((st, si) => {
      st.bars.forEach((bar, b) => {
        bar.voices.forEach((voice, v) => {
          if (voice.beats.every((bt) => bt.isEmpty)) return;
          let line = `B ${t.index} ${si} ${b} ${v}:`;
          for (const bt of voice.beats) {
            const grace = bt.graceType !== 0;
            line += grace ? ' g' : ` ${bt.duration < 0 ? 1 : bt.duration}`;
            if (!grace && bt.dots) line += `.${bt.dots}`;
            if (!grace && bt.tupletNumerator > 0 && bt.tupletNumerator !== bt.tupletDenominator) line += `t${bt.tupletNumerator}/${bt.tupletDenominator}`;
            if (bt.isEmpty) line += 'e';
            const ns = bt.notes.map((n) => st.isPercussion ? 'd'
              : `${n.string}:${n.fret}${n.isTieDestination ? 't' : ''}${n.isDead ? 'x' : ''}${n.isHammerPullOrigin ? 'h' : ''}${n.hasBend && n.bendPoints.some((p) => p.value !== 0) ? 'b' : ''}`).sort();
            line += `[${ns.join(',')}]`;
          }
          out.push(line);
        });
      });
    });
  }
}
process.stdout.write(out.join('\n') + '\n');
