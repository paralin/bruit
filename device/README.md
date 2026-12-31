# bruit.device

List PortAudio endpoints and open a single-owner playback or capture session.
This workspace is optional. It links PortAudio 19 on macOS and Linux, and
does not add FFI to Bruit's DSP package.

From this directory, build the endpoint listing program with
`blood build --release verify_device.main`. The callback fixture in
`blood test --release` feeds synthetic data through both ring directions
without opening a sound device.

Open a session and pre-fill the playback ring before calling `start`.
The caller supplies or reads interleaved float32 samples. Both calls return
complete frame counts. Check `stats` for the callback frame count, device
clock, exact ring drops, and separately reported host xrun events. A host
xrun flag supplies no count of affected frames.

When a running stream becomes inactive, `status` reports interruption.
Close it before re-enumerating and opening a replacement. A failed close
returns the session for retry. Device indices and endpoint clocks belong
to the current enumeration or session.
