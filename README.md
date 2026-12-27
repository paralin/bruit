# bruit

Audio effects, filters and sound card access for
[Blood](https://github.com/anomalyco/blood).

A bruit is the sound a doctor hears when blood rushes through a vessel. It is
also the French word for "noise".

bruit adds to Blood's own `audio` package, which has synthesizers, a sampler,
scores and loudness measurement. bruit adds effects that you can chain, precise
filters, streaming, and playing and recording through a sound card.

There is no code yet. [FEATURES.md](FEATURES.md) lists what we plan to build and
in which order.

## Packages

| Package | Contents |
|---|---|
| `bruit` | Effects, filters, spectral tools and streaming. Pure Blood, `caps: []`, no C |
| `bruit.device` | Playing and recording. Has a small C part for each system |

A program that only renders files never has to allow C code.

## License

[MIT](LICENSE)
