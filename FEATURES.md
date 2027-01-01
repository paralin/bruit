# Features

What bruit will do, in the order we need it. "Blood today" says what the `audio`
package already has, so that we reuse it or improve it upstream first.

## Rules for writing a feature

- Work from published papers, standards and formulas, and cite the source in the
  doc comment.
- Don't read, copy or translate audio code under the GPL or LGPL.
- Test what the effect does to sound: frequency response, gain curve, latency
  and tail.
- Never allocate, lock or do I/O while processing. Test it with
  `@budget(max_heap_allocs: 0)`.
- Give the same samples for every block size.
- Accept any sample rate.

## First: what a live engine needs

| Feature | What it does | Blood today |
|---|---|---|
| Processor contract | Prepare, process a block, reset, and report latency and tail | None |
| Chain | Runs effects in series and adds up their latency | None |
| Mix | Runs effects side by side, lines up their latency and sums them | None |
| Smoothed controls | Ramps every control, with a limit on how fast it can move | Some filters |
| Gain and polarity | Level in dB, and inversion | dB conversion |
| Biquad filters | Low-pass, high-pass, band-pass, notch, peak, low shelf and high shelf, in double precision | State-variable low-pass, high-pass, band-pass and notch, in single precision |
| Butterworth design | Low-pass, high-pass and band-pass of any order, also run forward and backward for zero phase | 24 dB/oct high-pass |
| Look-ahead limiter | Holds a ceiling in a stream, with optional true-peak detection | Whole buffers only |
| Real FFT | Double precision, with a plan you can reuse | Single precision, private plan |
| Overlap-add | Changes or creates sound one spectrum at a time | None public |
| Stream resampler | Any two rates, stereo, with a choice of quality | Mono, one quality |
| WAV streams | Reads, seeks and writes in pieces, and keeps the header valid after a crash | Whole files in memory |
| Seeded noise | A separate repeatable random stream for each voice | A simple generator |
| Sound card output | Lists devices, plays, reports the device clock and underruns, and survives a disconnect | None |
| Sound card input | Records, and counts dropped samples | None |

## Second: studio effects

| Feature | What it does | Blood today |
|---|---|---|
| Compressor | Threshold, ratio, knee, attack, release, and a sidechain input | Fixed attack and release |
| Noise gate | Threshold, range, attack, hold and release | None |
| Clipper | Hard and soft, oversampled | None |
| Distortion | Several curves, oversampled | Tape saturation |
| Bit and rate reduction | Fewer levels, fewer samples | Yes, for one bus |
| Delay | Time, feedback, a filter in the loop, mix | Ping-pong only |
| Chorus and flanger | Modulated delay with feedback | Chorus without feedback |
| Phaser | Modulated all-pass stages with feedback | One all-pass stage |
| Ladder filter | Low-pass, band-pass and high-pass outputs | Low-pass |
| Reverb | Size, decay by band, width, pre-delay and freeze | Yes, without width and freeze |
| Convolution | Mix control, and converts the impulse response to the stream's rate | Yes, without these two |
| Binaural placement | Puts a sound at a point around the head, with room reflections | None |
| Sample-exact events | Applies a control change or note on an exact sample | Inside `Studio` |
| VST3 plugin hosting | Loads `.vst3` effects and instruments with sample-accurate automation, MIDI, transport, and state | None |

## Third: time and pitch

A 3% tempo change must keep every partial of a bass note within 0.5 dB, and must
not smear drum hits.

| Feature | Blood today |
|---|---|
| Stretch time without changing pitch, in stereo | Mono, and loses bass |
| Shift pitch without changing length, in stereo | Mono, and loses bass |
| Follow a tempo or pitch curve | None |
| Keep drum hits sharp | None |
| Keep the character of a voice when shifting pitch | For speech only |

## Fourth: measuring music

These read a whole recording, so they may allocate.

| Feature | Blood today |
|---|---|
| Averaged power and cross-power of both channels | None |
| Lag between two signals | None |
| Tempo, beat phase and onset strength | None |
| Pitch classes and tuning | None |

## When something needs it

- Read and write AIFF, Ogg Vorbis and MP3. FLAC is in Blood's `flac` package.
- Read AAC and other formats through the system's decoder.
- MIDI input.
