# WSJT-X for DX Caliber

This is a modified distribution of WSJT-X 3.3.0-beta8, upstream commit
253133e, with DX Caliber revision 8 changes. The imported upstream archive
is wsjtx-3.3.0-beta8-src.tar.gz (SHA-256
62efd935eead4c66436a25b31fff23929386fe1d424025b2bc98b544fc8b7183).
See AUTHORS, COPYING, and the notices shipped with the source.

DX Caliber changes include macOS app/profile integration, local reporting,
Prepare QSO and Find Clear TX, display and log preferences, CAT Split
recovery and diagnostics, and late FT4 decoding. This is a DX Caliber
companion build and is independently versioned from DX Caliber.

## Build on Apple Silicon

Use Xcode, CMake, Ninja and pkg-config. Build the dependencies with the
upstream macOS recipes in `.github/scripts` and a shared parent directory for
the prefixes. The app deployment target is macOS 11.0 on arm64. Use the
checksum-pinned Qt and Boost sources, the controlled GNU Fortran 14.2
toolchain, and the WSJT-X macOS recipes for libusb, PortAudio, FFTW and Hamlib.
Hamlib 4.7.2 can be built with the recipe's configure options from its
distribution tarball, which already includes the configure script.

Run `Darwin/dxc/build-macos.sh /absolute/build /absolute/staging /absolute/dependencies`.
From a source archive, set `DXC_RELEASE_REVISION` to the full commit listed
with the matching release. The dependency prefixes are `qt-prefix`, `boost-static-prefix`, `fftw-prefix`,
`libusb-prefix`, `portaudio-prefix`, `hamlib-prefix` and `gfortran-prefix`.
Review the bundled libraries, static dependencies, and their source and
license notices before signing. Developer builds do not require the
publisher's signing credentials.

## Windows 11 x64 portable preview

For DX Caliber 68.1-catfix.1 and later, use DX Lab Suite Commander on
127.0.0.1 with the DXC CAT port, Data/Pkt and Split Operation None.
The Windows receive-only client includes DATA-U on local Commander dial
changes even when the previous band was already in DATA. DXC checks the
new dial and changes Main A mode only if needed. Mode None leaves mode
selection to the radio. Keep Enable Tx and Tune off.

DX Caliber Windows 72.1 adds **Prepare FT8** beside **Halt Tx**.
Use the same local CAT and USB settings as for the short USB check.
Choose standard FT8, Tx1 through Tx6, a Tx audio frequency from 200
to 3000 Hz and the desired even or odd sequence. **Prepare FT8** uses
the WSJT-X encoder and 48 kHz waveform generator to stage a single
low-level frame for review in DXC. No radio command is sent by this
button. Changing the selection or pressing **Halt Tx** cancels the
offer. Follow the DXC 72.1 bench guide to authorize one K4 TEST cycle.
Keep DXC in front and stay at the physical radio with KEY OUT and all
keyed accessories isolated. Use STOP TX or Escape in DXC to interrupt.
Verify RX at the K4. No repeats, normal PTT, Tune or live transmission.

Windows 70.1 pairs with the Windows 7.1 companion. In Settings → Audio,
select the K4 USB output, Mono and the K4 TEST audio checkbox. Apply
settings. Use the DXC guide before arming a WSJT-X audio test. Hold
**Test TX audio** in Settings → Radio. The companion supplies one
period of a fixed sine to the verified local DXC path. DXC owns the
one-second envelope, the USB output and the K4 TEST checks. A silent
**Test PTT** requires its own arm. Never operate unattended. Keep TEST
on and isolate downstream equipment throughout the checks.

Windows 69.1 adds a dedicated test gesture for local DXC only. Keep the
radio in TEST, isolate KEY OUT equipment and arm one WSJT-X test in DXC.
Hold Settings → Radio → Test PTT briefly, then verify RX on the K4.
This gesture never uses CmdTX or the audio modulator. Normal PTT stays off.
Use PTT Method CAT, Data/Pkt, Split Operation None and 127.0.0.1.
Do not enable tests with older DXC or a third-party Commander server.

This preview targets Windows 11 x64. Its bundled winpthreads runtime uses
synchronization APIs unavailable on Windows 7. The standard installer keeps
its own compatibility checks.

The DX Caliber portable workflow on the Windows feature branch uses the
Windows dependency recipes and the complete staged install. It checks the
FT8 and FT4 decoders, captured receive times, delayed decoding and in-memory
PSK Reporter packet construction. It also starts the extracted application
and decoder with the compiler runtime directories removed from PATH.

Check the ZIP against its SHA256 file, extract everything into a new
directory, then open `bin\wsjtx.exe`. Keep the supporting folders together.
The unsigned preview uses the Windows user profile for settings, logs and
data under the separate WSJT-X DXC Beta 8 Test instance name. See BUILD.txt
inside the ZIP for the exact revision and GitHub source link.

For a local receive check, start listening in DX Caliber on 127.0.0.1 port
2249. Confirm that same address and port under the primary UDP Server in
WSJT-X Reporting. Use Rig None and an existing receive audio input. Leave
Enable Tx, Tune, external spotting, uploads and Accept UDP requests off.
Compare new live FT8 and FT4 decodes in each window. DX Caliber can exclude
off-air playback, so file playback alone cannot verify live integration.
