<div align="center">
  <h1>bruit</h1>

  <h3>Real-time audio DSP in pure Blood</h3>

  <p>
    Filter, limit, place, stretch, and pitch-shift stereo audio with zero render-path allocations.
  </p>
</div>

--------

> **bruit extends [Blood]'s built-in `audio` package** with double-precision filters, look-ahead
> limiting, studio effects, binaural placement, stereo time-stretch, sound card I/O, and VST3
> plugin hosting. See [FEATURES.md](FEATURES.md) for the roadmap and design rules.

**bruit** is an MIT-licensed audio DSP library written in Blood. A *bruit* is the sound a doctor
hears when blood rushes through a vessel, and it is also the French word for "noise".

Every processor allocates its delay lines, lookup tables, and scratch buffers once during
preparation. After preparation, you pass caller-owned slices to process each block, and bruit runs
with zero heap allocations, locks, or I/O. The `bruit` package declares `caps: []`, so the Blood
compiler rejects any core DSP code that tries to access a file, socket, clock, or audio device.

Use bruit when you need repeatable, block-size-independent stereo DSP alongside Blood's own `audio`
package, which covers synthesizers, sampling, scores, and loudness measurement.

Features:

- **Zero-allocation render path.** Prepare a processor once and pass caller-owned slices.
  `process`, `drain`, `forward`, `inverse`, and `reset` allocate zero heap memory, verified with
  `@budget(max_heap_allocs: 0)`.
- **Capability checked.** The Blood compiler enforces the `bruit` package's empty `caps: []` list.
- **Block-size independent.** Every stateful processor produces bit-identical samples across
  1-frame, 128-frame, 256-frame, and uneven block splits.
- **Double-precision biquad filters.** Low-pass, high-pass, band-pass, notch, peak, low shelf, and
  high shelf filters from the W3C Audio EQ Cookbook, with stability validation and denormal
  suppression.
- **Arbitrary-order Butterworth filters.** Bilinear-prewarped low-pass, high-pass, and band-pass
  cascades of any positive order, plus offline forward-backward `zero_phase` filtering.
- **Look-ahead limiter.** Stereo-linked limiting over a sliding look-ahead window with a
  configurable ceiling, exponential release, and exact `drain` flushing. `prepare_true_peak` also
  catches peaks between samples.
- **Prepared composition.** `Chain` runs effects in series, and `Mix` runs chains in parallel and
  lines up their latencies. `Timeline` and `Slew` place and smooth control changes on exact samples.
- **Studio effects.** Compressor with sidechain, gate, oversampled waveshaper, bit and rate
  reduction, ladder filter, delay, chorus, flanger, phaser, reverb with freeze, and convolution.
- **Binaural placement.** `Binaural` puts a mono source at a point around a spherical head, with
  early reflections from a box-shaped room.
- **Time-stretch and pitch-shift.** `Stretcher` changes tempo and pitch separately along curves,
  keeps drum attacks and stereo cues, and can hold a voice's formants in place.
- **Spectral blocks.** `SpectralStream` hands you one stereo spectrum at a time and rebuilds the
  stream with overlap-add.
- **Reusable double-precision real FFT.** Half-size complex packing with fused radix-4/radix-8 base
  and SIMD radix-4 stages, precomputed twiddle tables, and reusable SoA scratch.
- **Measurements.** `StereoSpectrum` averages power and cross-power, `correlate` finds the lag between
  two signals, `find_beat_rate` and `fold_beats` find tempo and beat phase, `onset_strength` marks
  hits, and `pitch_classes` and `find_tuning` read key and tuning. These run offline and allocate.
- **Streaming stereo resampler.** Blackman-windowed sinc conversion between any two positive
  integer sample rates, with `Standard` (64-tap) and `High` (192-tap) quality modes, exact
  rational phase tables for common ratios, and interpolated tables for the rest.
- **Explicit latency and tail.** Processors report delay in frames (`latency_frames` or
  `latency_input_frames`) and `Tail` (`.Finite(n)` or `.Infinite`) so you can align parallel paths
  and flush streams cleanly.
- **Pure Blood DSP package.** The `bruit` package has no C code and no external dependencies beyond
  Blood's standard library.
- **VST3 plugin hosting.** The separate [`bruit.vst3`](vst3/README.md) sub-package scans, loads,
  and runs `.vst3` effects and instruments over the VST 3.7/3.8 binary COM ABI with zero external
  SDK dependencies and zero render-path allocations or locks.

## Getting started

You need the `blood` compiler. Run the test suite and the standalone render example from the
repository root:

```sh
blood test --release
blood run --release render.main
```

`render.main` is a capability-free (`caps: []`) program in
[examples/render](examples/render/main.blood) that generates 60 seconds (2,880,000 frames at
48 kHz) of stereo audio and runs it at both 128- and 256-frame block sizes through a biquad
low-pass filter, a 4th-order Butterworth band-pass filter, a look-ahead limiter, and a 48 kHz to
44.1 kHz high-quality resampler, along with 512- and 1024-sample FFT round trips. It exits with
status 0 when every check passes.

To inspect setup allocations versus render-path allocations, run the allocator profiler:

```sh
blood profile --release render.main --alloc
```

### Embedding

The DSP core lives in the `bruit` package at the repository root. The workspace includes one
offline example package, [`examples/render`](examples/render/main.blood), which declares `caps: []`
and depends on `bruit`:

```blood
Package {
    name: "render"
    caps: []
    deps: [Dep { name: "bruit", source: .Path { path: "../.." } }]
}
```

Prepare each processor up front, preallocate your working slices, and run the render loop inside a
zero-allocation budget:

```blood
namespace render

@budget(max_heap_allocs: 0)
priv fn render_block(
    mut eq: bruit.Filter,
    mut limiter: bruit.Limiter,
    input: [bruit.Frame],
    mut bus: [bruit.Frame],
    mut output: [bruit.Frame],
) -> u64 {
    let n = eq.process(input, mut bus)
    limiter.process(bus[0..n], mut output)
}

pub fn main() -> u8 {
    let .Some(eq) = bruit.Filter.butterworth(48000, 4, .HighPass(30.0)) else { return 1 }
    let .Some(limiter) = bruit.Limiter.prepare(48000, 96, 0.9, 0.05) else { return 1 }

    let input = Vec.filled(256, bruit.Frame.zero())
    let bus = Vec.filled(256, bruit.Frame.zero())
    let output = Vec.filled(256, bruit.Frame.zero())
    for i in 0..input.len() {
        let s = 1.2 * std.f64.sin(std.f64.TAU * 440.0 * i.to_f64() / 48000.0)
        input[i] = bruit.Frame { left: s, right: s }
    }

    let written = render_block(mut eq, mut limiter, input, mut bus, mut output)
    if written != input.len() { return 1 }

    // Flush the 96 delayed frames held in the limiter's look-ahead buffer.
    let drained = limiter.drain(mut output)
    if drained != limiter.latency_frames() { return 1 }
    0
}
```

All stereo audio uses double-precision `bruit.Frame { left: f64, right: f64 }` values. See
[examples/render/main.blood](examples/render/main.blood) for the full multi-processor render
fixtures, and run it with `blood run --release render.main`.

### Filters

`bruit.Filter` runs stereo biquad sections in double precision, built either directly with
`Filter.biquad` (and the `Filter.low_pass` shortcut) or as an arbitrary-order cascade with
`Filter.butterworth`:

```blood
let .Some(eq) = bruit.Filter.biquad(48000, 1000.0, 1.0, .Peak(3.0)) else { return }
let .Some(band) = bruit.Filter.butterworth(48000, 4, .BandPass(300.0, 8000.0)) else { return }

// Real-time block processing
let written = eq.process(input, mut output)

// Offline zero-phase pass (forward then backward, in place)
band.zero_phase(mut offline_buffer)
```

- `Biquad` supports `.LowPass`, `.HighPass`, `.BandPass`, `.Notch`, `.Peak(db)`, `.LowShelf(db)`,
  and `.HighShelf(db)`. `Filter.low_pass(rate, cutoff, q)` is shorthand for
  `Filter.biquad(rate, cutoff, q, .LowPass)`.
- `Butterworth` supports `.LowPass(hz)`, `.HighPass(hz)`, and `.BandPass(lo, hi)` of any positive
  `order`. A band-pass doubles the prototype order and normalizes each section at band center.
- Cutoffs must satisfy `0 < hz < rate / 2` (with `lo < hi` for band-pass), `q` must be finite and
  positive, and `order` must be at least `1`. Peak and shelf gains are in dB. Shelves use a
  monotonic slope (`S = 1`) and ignore `q` after checking that it is positive and finite. Invalid
  or unstable designs return `.None`.
- `process(input, mut output)` filters `min(input.len(), output.len())` frames and returns that
  count. Retain any unconsumed tail of `input` for the next call.
- `latency_frames()` returns `0`, and `tail()` returns `.Infinite`. Call `reset()` to zero the
  filter's delay state before starting a new stream.
- `zero_phase(mut samples)` runs forward and then backward in place over an offline buffer,
  resetting the filter before each pass and after finishing. It squares the magnitude response and
  cancels phase shift; samples near the buffer edges contain the startup transient.
- Each section runs in transposed direct form II and flushes subnormal state values below
  `std.f64.MIN_POSITIVE` to `0.0`.

### Look-ahead limiter

`bruit.Limiter` holds a stereo-linked sample-peak ceiling over a sliding look-ahead window,
delaying the signal by `look_ahead_frames` so the limiter reduces gain before an upcoming peak
reaches the output:

```blood
let .Some(limiter) = bruit.Limiter.prepare(48000, 96, 0.891, 0.05) else { return }

// Process blocks in a loop
let written = limiter.process(input, mut output)

// Flush the look-ahead delay at end of stream
while true {
    let flushed = limiter.drain(mut output)
    if flushed == 0 { break }
    // Consume output[0..flushed]
}

// Clear delay history and gain state before starting another stream
limiter.reset()
```

- `Limiter.prepare(rate, look_ahead_frames, ceiling, release_seconds)` returns `.None` unless
  `rate > 0`, `ceiling` is finite and positive, and `release_seconds` is finite and non-negative.
- The limiter tracks `max(|left|, |right|)` across `look_ahead_frames + 1` frames for both channels
  together and recovers gain exponentially with time constant `release_seconds` (`0.0` recovers
  immediately).
- `latency_frames()` returns `look_ahead_frames`, and `tail()` returns `.Finite(look_ahead_frames)`.
- `process(input, mut output)` consumes `min(input.len(), output.len())` frames and returns that
  count. Supply finite sample values.
- `drain(mut output)` feeds silence through the delay line to flush the remaining frames. Call it
  until it returns `0` with a non-empty `output` slice. If you pass an empty `output` slice,
  `drain` makes no progress and returns `0`.
- After you start draining, `process` returns `0` until you call `reset()`.

### Real FFT

`bruit.RealFft` prepares a reusable double-precision real transform using half-size complex packing
with fused radix-4/radix-8 base and SIMD radix-4 stages, storing its permutation order, packed
twiddle factors, and SoA scratch inside the plan:

```blood
let .Some(fft) = bruit.RealFft.prepare(1024) else { return }

let input = Vec.filled(1024, 0.0f64)
let spectrum = Vec.filled(fft.bins(), bruit.Bin { re: 0.0, im: 0.0 })
let output = Vec.filled(1024, 0.0f64)

if fft.forward(input, mut spectrum) {
    // Inspect or modify spectrum[0..fft.bins()] (0 = DC, fft.bins() - 1 = Nyquist).
    let _ = fft.inverse(spectrum, mut output)
}
```

- `RealFft.prepare(size)` requires `size` to be a non-zero power of two (including `1`), and
  returns `.None` otherwise.
- `bins()` returns `size / 2 + 1`, covering the non-negative frequencies from DC through Nyquist as
  `bruit.Bin { re: f64, im: f64 }`.
- `forward(input, mut output)` computes the unnormalized DFT. `inverse(input, mut output)`
  reconstructs negative bins by complex conjugation, ignores imaginary components at DC and
  Nyquist, and scales by `1 / N` so a forward-inverse pair recovers the input.
- Both methods check slice lengths before writing and return `false` without modifying `output` if
  the lengths do not match `size` and `fft.bins()`.
- Each transform overwrites its internal scratch from `input`, so you can reuse one `RealFft`
  across unrelated blocks without a separate reset.

### Streaming resampler

`bruit.Resampler` converts stereo streams between any two positive integer sample rates in Hz using
Blackman-windowed sinc interpolation:

```blood
let .Some(resampler) = bruit.Resampler.prepare(48000, 44100, .High) else { return }
let output = Vec.filled(256, bruit.Frame.zero())

// Feed input until every frame is consumed, carrying over any unconsumed tail
let pos = 0u64
while pos < input.len() {
    let counts = resampler.process(input[pos..], mut output)
    pos += counts.consumed
    if counts.written > 0 {
        // Consume output[0..counts.written]
    }
}

// Drain zero-extended tail frames at end of stream
while true {
    let flushed = resampler.drain(mut output)
    if flushed == 0 { break }
    // Consume output[0..flushed]
}

resampler.reset()
```

- `Resampler.prepare(source, target, quality)` returns `.None` if either rate is `0`.
- `ResampleQuality.Standard` uses 64 taps (`latency_input_frames() == 32`). `ResampleQuality.High`
  uses 192 taps (`latency_input_frames() == 96`). When source and target rates match, `Resampler`
  copies frames straight through with `0` latency and bit-identical samples.
- Common rational rate pairs use exact polyphase tables (`target / gcd(source, target)` phases).
  Longer phase periods interpolate between the rows of a bounded 1024-phase table.
- The resampler needs `latency_input_frames() + 1` input frames before it emits the first centered
  output frame, so initial `process` calls can consume input while writing `0` output frames.
- `process(input, mut output)` returns `Counts { consumed, written }`. Pass a non-empty `output`
  slice and supply any unconsumed tail of `input` on the next call. If you pass an empty `output`
  slice, `process` consumes no input and returns `Counts { consumed: 0, written: 0 }`.
- `drain(mut output)` zero-extends the stream so `process` and `drain` together emit
  `ceil(input_frames * target / source)` total frames. Call `drain` until it returns `0` with a
  non-empty `output` slice.
- After you start draining, `process` returns `Counts { consumed: 0, written: 0 }` until you call
  `reset()`.

### Time-stretch and pitch-shift

`bruit.Stretcher` changes the duration and pitch of a stereo stream independently. A list of points
sets both along the source:

```blood
let curve = [
    bruit.StretchPoint { frame: 0, stretch: 1.0, pitch: 1.0 },
    bruit.StretchPoint { frame: 480000, stretch: 1.03, pitch: 1.0 },
]
let .Some(stretcher) = bruit.Stretcher.prepare(48000, curve, false) else { return }

let pos = 0u64
while pos < input.len() {
    let counts = stretcher.process(input[pos..], mut output)
    pos += counts.consumed
    // Consume output[0..counts.written]
}
while true {
    let flushed = stretcher.drain(mut output)
    if flushed == 0 { break }
    // Consume output[0..flushed]
}
```

- `stretch` multiplies duration and `pitch` multiplies frequency. Values between two points follow
  a straight line over source frames and hold beyond the ends. Two points on one frame make a step.
  Each ratio, and their product, must stay within `0.25` to `4.0`.
- `process` and `drain` together emit the curve's total output length, rounded to the nearest
  frame. The output is identical for any split into blocks.
- `Stretcher` detects each hit and copies its attack without stretching it, then recovers its place
  in the curve. It stretches hits within about 0.1 s of the last one like any other sound, which
  softens very fast rolls.
- Pass `true` as the third argument to hold the formants of a voice in place while its pitch moves.
- Stretching changes how partials line up, which can raise peaks. Limit the result.
- `latency_input_frames()` reports the source frames needed before the first output frame, about
  0.18 s for a constant ratio near one. The stretcher does its work in bursts, one hop at a time.

### VST3 plugin hosting

The separate [`bruit.vst3`](vst3/README.md) sub-package hosts `.vst3` audio effects and MIDI
instruments over the published VST 3.7/3.8 binary COM ABI with no external SDK dependency. Add it
with `allow_ffi: true` so the pure-Blood `bruit` core stays free of C code:

```blood
Package {
    name: "host"
    caps: []
    deps: [Dep { name: "bruit.vst3", source: .Path { path: "vst3" }, allow_ffi: true }]
}
```

Open a bundle once off the audio thread, then queue sample-accurate automation or MIDI events and
process interleaved stereo blocks inside a zero-allocation budget:

```blood
provide { bruit.vst3.Native } {
    let paths = bruit.vst3.scan_paths()?
    let classes = bruit.vst3.probe(paths[0])?
    let plugin = bruit.vst3.Plugin.open(paths[0], classes[0].id, 48000, 256, .Realtime)?

    let input = Vec.filled(256 * 2, 0.0f64)
    let output = Vec.filled(256 * 2, 0.0f64)
    let _ = plugin.queue_param(0, 64, 0.75)
    let frames = plugin.process_f64(input.view_of(), mut output)
    plugin.close()?
}
```

- `scan_paths()` searches standard OS VST3 directories, and `probe(path)` lists every exported
  factory class with its 32-character hex class ID, category, subcategories, vendor, and version.
- `Plugin.open(path, class_id, rate, max_block, mode)` wires single-component and split-component
  controllers, negotiates multi-bus layouts (deactivating aux buses), and selects 64-bit
  `kSample64` processing when the plugin supports it, falling back to 32-bit `kSample32`. Pass
  `class_id: ""` to open the first `Audio Module Class`.
- `process_f64` and `process_f32` accept interleaved stereo slices (`[L0, R0, L1, R1, ...]`), slice
  queued parameter changes and sorted MIDI events (`queue_note_on`, `queue_note_off`,
  `queue_poly_pressure`) across `max_block` chunks, and allocate zero heap memory and take zero
  locks. For mono inputs, the host downmixes stereo with `0.5 * (L + R)`; for mono outputs, it
  duplicates channel 0 to both channels.
- `set_transport` updates tempo, time signature, and play state in `ProcessContext`. `set_param`
  updates the controller on the control thread and queues an offset-0 change, while `queue_param`
  stays strictly audio-thread safe.
- `get_state` and `set_state` serialize and restore arbitrary-size component and controller state,
  `latency_frames()` and `tail()` report delay and tail, and `reset()` deactivates and reactivates
  the component. Call `close()` to consume the linear `Plugin` handle and tear down the plugin. See
  [vst3/README.md](vst3/README.md) for verification commands.

## Processor contract

Every processor validates its configuration up front and runs synchronously on caller-owned slices:

| Processor | Prepare | Render | Drain | Latency | Tail | Reset |
| --- | --- | --- | --- | --- | --- | --- |
| `Filter` | `Filter.low_pass`, `Filter.biquad`, `Filter.butterworth` | `process(in, mut out) -> u64`, `zero_phase(mut buf)` | none | `latency_frames() -> 0` | `tail() -> .Infinite` | `reset()` |
| `Limiter` | `Limiter.prepare(rate, look_ahead, ceiling, release)` | `process(in, mut out) -> u64` | `drain(mut out) -> u64` | `latency_frames() -> look_ahead` | `tail() -> .Finite(look_ahead)` | `reset()` |
| `Compressor`, `Gate` | `prepare(rate, config)` | `process(in, mut out) -> u64`, `Compressor.process_sidechain(in, key, mut out) -> u64` | none | `latency_frames() -> 0` | `tail() -> .Finite(0)` | `reset()` |
| `Waveshaper` | `prepare(rate, curve, level)` | `process(in, mut out) -> u64` | none | `latency_frames()` | `tail()` | `reset()` |
| `Reducer`, `Ladder` | `Reducer.prepare(bits, hold)`, `Ladder.prepare(rate, cutoff, resonance, response)` | `process(in, mut out) -> u64` | none | `latency_frames() -> 0` | `tail()` | `reset()` |
| `Delay`, `Phaser` | `Delay.prepare`, `Delay.modulated`, `Phaser.prepare` | `process(in, mut out) -> u64` | none | `latency_frames() -> 0` | `tail()` | `reset()` |
| `Reverb` | `Reverb.prepare(rate, config)` | `process(in, mut out) -> u64` | none | `latency_frames() -> 0` | `tail() -> .Infinite` | `reset()` |
| `Convolver` | `Convolver.prepare(rate, impulse_rate, impulse, hop, mix)` | `process(in, mut out) -> u64` | `drain(mut out) -> u64` | `latency_frames() -> hop` | `tail()` | `reset()` |
| `Binaural` | `Binaural.prepare(rate, config, position)` | `process(mono, mut out) -> u64` | none | `latency_frames()` | `tail()` | `reset()` |
| `Chain`, `Mix` | `Chain.prepare(stages)`, `Mix.prepare(paths)` | `process(in, mut out) -> u64` | `drain(mut out) -> u64` | `latency_frames()` | `tail()` | `reset()` |
| `RealFft` | `RealFft.prepare(size)` | `forward(in, mut out) -> bool`, `inverse(in, mut out) -> bool` | none | none | none | none needed |
| `Resampler` | `Resampler.prepare(source, target, quality)` | `process(in, mut out) -> Counts` | `drain(mut out) -> u64` | `latency_input_frames() -> 0, 32, or 96` | drains to `ceil(in * target / source)` frames | `reset()` |
| `Stretcher` | `Stretcher.prepare(rate, points, preserve_formants)` | `process(in, mut out) -> Counts` | `drain(mut out) -> u64` | `latency_input_frames()` | drains to the curve's length | `reset()` |

`Resampler` and `Stretcher` have no `tail()` method, because each drains to a fixed total length. Check the `Option` returned
by preparation before rendering, and call `reset()` on stateful processors before reusing them for
an independent stream.

## Status

bruit is in active development, and its public API may still change. The features in the first three
sections of [FEATURES.md](FEATURES.md) work today. Two limits apply to sound cards: playback has
only had a short run on one Mac, and recording and unplugging have only been tested with a
simulated device.

More file formats, beat detection, and MIDI input wait for a program that needs them.

## Architecture

The DSP core is a single Blood package at the repository root, with a standalone example in the
workspace:

| Path | Contents |
| --- | --- |
| `package.blood` | `bruit` package manifest (`caps: []`, pure Blood, no C) |
| `filter.blood` | `Frame`, `Tail`, `Biquad`, and `Filter` (`low_pass`, `biquad`, `process`, `zero_phase`, `reset`) |
| `butterworth.blood` | `Butterworth` and `Filter.butterworth` arbitrary-order cascades |
| `limiter.blood` | `Limiter`: stereo-linked sample-peak look-ahead limiting and `drain` |
| `fft.blood` | `Bin` and `RealFft`: reusable radix-2 double-precision real transforms |
| `resampler.blood` | `ResampleQuality`, `Counts`, and `Resampler`: streaming stereo windowed-sinc conversion |
| `true_peak.blood`, `offline.blood` | inter-sample peak estimates and reflected zero-phase filtering |
| `routing.blood`, `controls.blood` | `Gain`, `Chain`, `Mix`, `Timeline`, `Slew`, `SmoothedBiquad`, and `NoiseVoice` |
| `dynamics.blood`, `shaping.blood` | `Compressor`, `Gate`, `Waveshaper`, `Reducer`, and `Ladder` |
| `delay.blood`, `room.blood`, `convolution.blood` | `Delay`, `Phaser`, `Reverb`, and `Convolver` |
| `spectral.blood` | `SpectralStream`: stereo overlap-add spectra |
| `binaural.blood` | `Binaural`: a source around a spherical head in open space or a room |
| `stretch.blood`, `time_map.blood`, `onset.blood`, `formants.blood` | `Stretcher`, its curves, hit detection, and formant envelope |
| `wav/` | `bruit.wav`: WAV reading and writing that keeps every checkpointed frame after a crash |
| `device/` | `bruit.device`: sound card playback and recording through PortAudio |
| `vst3/` | [`bruit.vst3`](vst3/README.md): VST3 effect and instrument hosting over the VST 3.7/3.8 binary COM ABI |
| `*_tests.blood` | accuracy, block-partition, and `@budget(max_heap_allocs: 0)` tests beside each file |
| `examples/render/` | capability-free (`caps: []`) consumer with one timed render per group of processors |
| `FEATURES.md` | roadmap, comparison with Blood's `audio` package, and DSP rules |

Sound card playback and recording live in `bruit.device` (over PortAudio), and VST3 plugin
hosting lives in `bruit.vst3` (a self-contained C11 COM host shim with no external SDK dependency).
A program that only processes or renders audio depends only on `bruit` and never has to allow C
code or device capabilities.

## Performance and accuracy

Measured on Apple arm64 in release mode over 60 seconds of 48 kHz stereo audio (2,880,000 input
frames per block processor, and `2,880,000 / N` transform pairs for FFT, medians of five runs):

| Workload | Block or transform size | Elapsed | Normalized time |
| --- | --- | --- | --- |
| Biquad + 4th-order Butterworth band-pass + limiter | 128 frames | 59.43 ms | 20.64 ns per input frame |
| Biquad + 4th-order Butterworth band-pass + limiter | 256 frames | 58.38 ms | 20.27 ns per input frame |
| Real FFT forward and inverse pair | 512 samples | 31.26 ms | 5.56 us per pair |
| Real FFT forward and inverse pair | 1024 samples | 33.63 ms | 11.96 us per pair |
| High-quality 48 kHz to 44.1 kHz stereo resampler | 128 frames | 429.01 ms | 148.96 ns per input frame |
| High-quality 48 kHz to 44.1 kHz stereo resampler | 256 frames | 429.94 ms | 149.29 ns per input frame |

`blood profile --release render.main --alloc` reports 40 allocations (589.3 KiB), all in
preparation and fixture buffers, with zero heap allocations and zero buffer copies in the render
loops.

Accuracy verified in the test suite:

- **Filters.** Biquad impulse responses match their analytic complex responses within `1e-6` at DC,
  cutoff, and Nyquist. Odd and even Butterworth designs hit their `-3 dB` (`0.5` squared magnitude)
  band edges within `1e-6`, and `zero_phase` matches squared magnitude within `1e-6` at interior
  samples.
- **Limiter.** Sample output stays at or below `ceiling + 1e-9` and matches the reference
  sliding-window gain curve within `1e-6` across block boundaries.
- **Real FFT.** Matches a direct double-precision DFT within `1.75e-14` on short test spectra, with
  a maximum forward-inverse round-trip error of `2.22e-16` across tested sizes.
- **Resampler.** At 48 kHz to 44.1 kHz in `.High` mode, steady-state gain error at 1 kHz is
  `-3.5e-9 dB` and rejection on a 23 kHz alias tone is `-91.80 dB`.
- **Stretcher.** A 3% tempo change keeps six partials of a 41.2 Hz note within `0.22 dB` and `0.1`
  cents, and copies the attack of an isolated drum hit to its exact frame. Under a loud bass note,
  hits stay within `0.5 ms` and their rise can widen by about `2 ms`. Rendering runs about 28 times
  faster than real time, or 13 times with formants held.

## Real-time model

- **Prepare off the audio thread.** Constructors allocate buffers and build lookup tables. Run them
  during setup, never inside an audio callback.
- **Zero render-path allocations, locks, or I/O.** `process`, `drain`, `forward`, `inverse`, and
  `reset` touch only the prepared struct and caller-owned slices, checked with
  `@budget(max_heap_allocs: 0)` and enforced package-wide by `caps: []`.
- **Bounded per-frame work.** `Filter` visits its prepared section count per frame, `Resampler`
  reads a fixed 64- or 192-tap window per output frame, and `RealFft` runs `O(N log N)`
  butterflies. In `Limiter`, each peak enters and leaves the sliding window once, though one step
  can evict up to `look_ahead_frames` earlier peaks from the deque.
- **Denormal and numerical guards.** `Filter` flushes subnormal delay states below
  `std.f64.MIN_POSITIVE` to `0.0` and rejects unstable poles during preparation. `Limiter` expects
  finite sample inputs.
- **Pure Blood isolation.** `bruit` contains no C code and no external dependencies. Sound
  card I/O lives in `bruit.device` and VST3 plugin hosting lives in `bruit.vst3`, so offline DSP
  tools never inherit C or device capabilities.
- **Clean-room MIT.** Each algorithm comes from published papers and standards cited beside the
  code, without reading, copying, or translating GPL or LGPL audio code.

## Development

Run these commands from the repository root:

```sh
blood check
blood lint
blood test --release
blood run --release render.main
blood profile --release render.main --alloc
```

Test files sit beside the code they cover as `<feature>_tests.blood`.

## References

bruit implements its DSP algorithms from published papers and standards:

- Robert Bristow-Johnson, [W3C Audio EQ Cookbook] (biquad filter coefficients and bilinear
  prewarping).
- S. Butterworth, "On the Theory of Filter Amplifiers", *Experimental Wireless and the Wireless
  Engineer*, 1930 (Butterworth filter poles).
- J. W. Cooley and J. W. Tukey, "An Algorithm for the Machine Calculation of Complex Fourier
  Series", *Mathematics of Computation*, 1965 (radix-2 FFT).
- J. O. Smith, "Windowed Sinc Interpolation", *Physical Audio Signal Processing* (windowed-sinc
  resampling).
- R. O. Duda and W. L. Martens, "Range Dependence of the Response of a Spherical Head Model",
  *JASA*, 1998 (binaural placement).
- J. B. Allen and D. A. Berkley, "Image Method for Efficiently Simulating Small-Room Acoustics",
  *JASA*, 1979 (room reflections).
- J. Laroche and M. Dolson, "Improved Phase Vocoder Time-Scale Modification of Audio", *IEEE
  Transactions on Speech and Audio Processing*, 1999 (time-stretch).
- A. Röbel and X. Rodet, "Efficient Spectral Envelope Estimation and its Application to Pitch
  Shifting and Envelope Preservation", *DAFx*, 2005 (formant preservation).

The reverb, convolution and dynamics cite their sources beside the code.

## License

[MIT](LICENSE)

[Blood]: https://github.com/anomalyco/blood
[W3C Audio EQ Cookbook]: https://www.w3.org/TR/audio-eq-cookbook/
