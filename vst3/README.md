# bruit.vst3

VST3 plugin hosting for Blood over the published VST 3.7/3.8 binary COM ABI.

`bruit.vst3` keeps its C11 host shim separate from the pure-Blood `bruit` core
package (`caps: []`) so programs that only run built-in DSP never enable FFI.
It has zero external SDK dependencies: on macOS the host loads CoreFoundation at
runtime via `dlopen` for `.vst3` bundle resolution (with a POSIX `Contents/MacOS/`
fallback) and calls `bundleEntry`/`bundleExit`, and on Linux it uses
`dlopen` with `ModuleEntry`/`ModuleExit`.

## Capabilities

- Scan OS VST3 directories (`scan_paths`) and inspect factory classes (`probe`).
- Open single-component and split-component effects and instruments (`Plugin.open`),
  including multi-bus plugins (aux buses are deactivated cleanly).
- Process interleaved stereo `f64` or `f32` audio with zero Blood heap allocations
  (`@budget(max_heap_allocs: 0)`) and zero C allocations or locks in `process_f64`,
  `process_f32`, `set_transport`, `queue_param`, and `queue_note_*`. Mono inputs
  downmix stereo with `0.5 * (L + R)`; mono outputs duplicate channel 0 to L and R.
  The host uses 64-bit native processing when the plugin supports `kSample64` and
  falls back to 32-bit otherwise.
- Sample-accurate parameter automation (`Plugin.queue_param`, up to 64 parameters and
  64 points per parameter per block), MIDI events (`queue_note_on`, `queue_note_off`,
  `queue_poly_pressure`, up to 256 events per block, sorted by sample offset), and
  transport context (`Plugin.set_transport`).
- Control-thread parameter updates (`set_param`), arbitrary-size state save and restore
  (`get_state` / `set_state`), `latency_frames`, `tail`, control-thread `reset`
  (deactivates and reactivates the component), and linear `Plugin.close`.

## Verification

```sh
cd vst3
blood check
blood lint
blood test --release --timeout 30
```
