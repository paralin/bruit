# bruit

Audio effects, filters and sound card access for
[Blood](https://github.com/anomalyco/blood).

A bruit is the sound a doctor hears when blood rushes through a vessel. It is
also the French word for "noise".

bruit adds to Blood's own `audio` package, which has synthesizers, a sampler,
scores and loudness measurement. bruit adds effects that you can chain, precise
filters, streaming, and playing and recording through a sound card.

The first library increment provides stereo biquads and Butterworth filters,
a sample-peak look-ahead limiter, a reusable double-precision real FFT, and
a streaming stereo resampler. [FEATURES.md](FEATURES.md) tracks the broader
library and device work.

Prepare each processor before rendering, then pass in caller-owned buffers.
The filter and limiter consume the prefix that fits and report latency and
tail in frames. The resampler reports separate consumed and written counts.
Reuse any unconsumed input on the next call, then drain to finish the stream.
Reset before reusing a processor for a new stream.

With Blood 0.0.26 (compiler commit `e111df73`), run `blood test --release`
from the workspace root. Run the separate capability-free consumer with
`blood run --release render.main`. The consumer exercises 60 seconds of
generated input per block size. Use `blood profile --release render.main
--alloc` to inspect setup versus render allocations.

## Packages

| Package | Contents |
|---|---|
| `bruit` | Effects, filters, spectral tools and rate conversion. Pure Blood, `caps: []`, no C |
| `bruit.device` (planned) | Playing and recording. Has a small C part for each system |

A program that only renders files never has to allow C code.

## License

[MIT](LICENSE)
