<div align="center">
  <h1>bruit</h1>

  <h3>Stereo audio DSP in pure Blood</h3>

  <p>Filter, limit, analyze, and resample audio with caller-owned buffers.</p>
</div>

--------

**bruit** is an MIT-licensed DSP library for [Blood]. Use it to process stereo
audio in blocks, analyze real-valued signals, or convert a stream to another
sample rate. Blood's `audio` package provides synthesizers, sampling, scoring,
and loudness measurement.

- **Filters.** Seven double-precision biquad responses and Butterworth
  low-pass, high-pass, and band-pass designs, with forward/backward filtering
  for offline use.
- **Look-ahead limiter.** Hold a sample-peak ceiling with stereo-linked gain and
  a configurable release time.
- **Real FFT.** Reuse one double-precision plan for forward and inverse transforms.
- **Stereo resampler.** Convert between integer sample rates at two quality
  settings, with separate counts for frames consumed and written.
- **Prepared processing.** Allocate state and scratch space up front. The
  render path uses caller-owned buffers and performs no heap allocation, locking,
  or I/O. The package declares `caps: []` and uses pure Blood.

## Getting started

From the repository root, use Blood 0.0.26 (verified at compiler commit
`e111df73`) to run the standalone render example:

```sh
blood run --release render.main
```

The example generates its own input and exits with status 0 on success. It
exercises each processor and runs 60-second fixtures at two sizes. See
[examples/render](examples/render/main.blood) for the calls and allocation budgets.

## Embedding

For a local checkout, add Bruit as a path dependency in your Blood workspace.
The [example manifest](examples/render/package.blood) declares it like this:

```blood
Package {
    name: "render"
    caps: []
    deps: [Dep { name: "bruit", source: .Path { path: "../.." } }]
}
```

Prepare a filter once and reuse it across blocks. This program filters one
stereo impulse at 48 kHz with a 4 kHz cutoff:

```blood
namespace render

pub fn main() -> u8 {
    let .Some(filter) = bruit.Filter.low_pass(48000, 4000.0, 0.7071067811865475) else {
        return 1
    }
    let input = [
        bruit.Frame { left: 1.0, right: 0.0 },
        bruit.Frame.zero(),
    ]
    let output = [bruit.Frame.zero(), bruit.Frame.zero()]
    if filter.process(input, mut output) == input.len() { 0 } else { 1 }
}
```

| API | What the caller provides |
| --- | --- |
| [`Filter`](filter.blood) and [`Limiter`](limiter.blood) | Input and output frame slices. They process the shared prefix and report latency and tail in frames. |
| [`RealFft`](fft.blood) | Sample and spectrum buffers sized for the prepared transform. |
| [`Resampler`](resampler.blood) | Input and output frame slices. Advance them by the returned counts and drain at the end of the stream. |

Reset a stateful processor before starting an independent stream.

## Development

```sh
blood test --release
blood check
blood lint
blood profile --release render.main --alloc
```

[FEATURES.md](FEATURES.md) tracks the planned work, including routing, studio
effects, time and pitch processing, and the separate `bruit.device` package.

The name *bruit* is French for “noise.” In medicine, a bruit is the sound of
blood rushing through a vessel.

## License

[MIT](LICENSE)

[Blood]: https://github.com/anomalyco/blood
