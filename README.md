# bruit

Audio effects, filters and sound card access for
[Blood](https://github.com/anomalyco/blood).

A bruit is the sound a doctor hears when blood rushes through a vessel. It is
also the French word for "noise".

bruit adds to Blood's own `audio` package, which has synthesizers, a sampler,
scores and loudness measurement. bruit adds effects that you can chain, precise
filters, streaming, and playing and recording through a sound card.

The core currently provides a prepared stereo low-pass filter.
[FEATURES.md](FEATURES.md) lists the remaining features.

With Blood 0.0.26 (compiler commit `e111df73`), run `blood test --release`
from the workspace root. Run the separate capability-free consumer with
`blood run --release render.main`.

## Packages

| Package | Contents |
|---|---|
| `bruit` | Effects, filters, spectral tools and streaming. Pure Blood, `caps: []`, no C |
| `bruit.device` | Playing and recording. Has a small C part for each system |

A program that only renders files never has to allow C code.

## License

[MIT](LICENSE)
