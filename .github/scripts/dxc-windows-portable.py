"""Package the complete staged Windows tree and verify the extracted preview."""

from hashlib import sha256
import os
from pathlib import Path
import struct
from zipfile import ZIP_DEFLATED, ZipFile

ROOT = "WSJT-X for DX Caliber"
REQUIRED = ("bin/wsjtx.exe", "bin/jt9.exe", "bin/Qt5Core.dll", "bin/qt.conf",
            "bin/libfftw3f-3.dll", "bin/libfftw3f_threads-3.dll",
            "plugins/platforms/qwindows.dll", "plugins/sqldrivers/qsqlite.dll")


def verify(root):
    for name in REQUIRED:
        if not (root / name).is_file():
            raise SystemExit(f"Missing portable component: {name}")
    if not any((root / "plugins/audio").glob("*.dll")):
        raise SystemExit("Missing audio plugins")
    binaries = [p for p in root.rglob("*") if p.suffix.lower() in {".dll", ".exe"}]
    for path in binaries:
        with path.open("rb") as file:
            if file.read(2) != b"MZ":
                raise SystemExit(f"Invalid DOS header in {path}")
            file.seek(60)
            offset, = struct.unpack("<I", file.read(4))
            file.seek(offset)
            if file.read(6) != b"PE\0\0\x64\x86":
                raise SystemExit(f"Expected Windows AMD64 binary in {path}")
    print(f"Verified {len(binaries)} x64 binaries and required Qt plugins")


def package():
    version = os.environ["VERSION"]
    revision = os.environ["GITHUB_SHA"]
    source = f"https://github.com/{os.environ['GITHUB_REPOSITORY']}/tree/{revision}"
    stage = Path("stage-main")
    verify(stage)
    out = Path("portable")
    out.mkdir()
    name = f"WSJT-X-for-DX-Caliber-{version}-Windows-x64"
    archive = out / (name + ".zip")
    with ZipFile(archive, "x", ZIP_DEFLATED) as bundle:
        for path in sorted(stage.rglob("*")):
            if path.is_file():
                bundle.write(path, ROOT + "/" + path.relative_to(stage).as_posix())
        for notice in ("COPYING", "AUTHORS", "TRADEMARK.md", "DXC-RELEASE.md",
                       "doc/BOOST-LICENSE.txt"):
            bundle.write(notice, ROOT + "/notices/" + Path(notice).name)
        bundle.writestr(ROOT + "/BUILD.txt",
                        f"WSJT-X for DX Caliber {version} (Windows 11 x64)\r\n"
                        f"Source revision {revision}\r\n{source}\r\n"
                        "See notices/COPYING and AUTHORS for licensing and credits.\r\n")
        bundle.writestr(ROOT + "/START-HERE.txt",
                        "Windows 11 x64 unsigned development preview\r\n"
                        "Extract the entire ZIP into a new folder. Open bin\\wsjtx.exe.\r\n"
                        "Keep bin, plugins and share together. The DXC profile saves settings in Windows.\r\n"
                        "K4 TEST only. No live TX, Tune or repeats. Stay at the radio.\r\n"
                        "For DX Caliber Windows 72.1 use Direct K4 LAN and start CAT.\r\n"
                        "For CAT select DX Lab Suite Commander, 127.0.0.1:5003 (or your DXC port),\r\n"
                        "Data/Pkt and Split Operation None. Leave Enable Tx and Tune off.\r\n"
                        "Isolate all KEY OUT equipment first. Set TEST on the physical K4.\r\n"
                        "For silent PTT arm WSJT-X in DXC and briefly hold Test PTT. Verify RX.\r\n"
                        "For audio choose the K4 USB output, Mono, and enable K4 TEST audio under Audio.\r\n"
                        "Apply settings. Set LINE IN to SOUNDCARD and use Main A DATA-A with Split and VOX off.\r\n"
                        "Arm WSJT-X audio in DXC. Hold Test TX audio briefly. Verify RX on the K4.\r\n"
                        "The tone is limited to one second. See the six DXC checks before arming.\r\n"
                        "For one FT8 cycle select Tx1 to Tx6, Tx audio 200 to 3000 Hz and Tx even/1st.\r\n"
                        "Click Prepare FT8 here. This only stages audio. Review and authorize one slot\r\n"
                        "in DXC Transmit readiness. Keep DXC active. STOP TX or Escape cancels in DXC.\r\n"
                        "In Settings > Audio > Receive from select DX Caliber Main A or Sub B.\r\n"
                        "Windows soundcard keeps USB available. Use Rig None or DX Lab Suite Commander.\r\n"
                        "Turn off PSK Reporter, WSPR uploads and Accept UDP requests for testing.\r\n"
                        "Send primary UDP reports to 127.0.0.1 port 2249 for local DX Caliber.\r\n")
    check = Path("extracted preview")
    check.mkdir()
    with ZipFile(archive) as bundle:
        bundle.extractall(check)
    verify(check / ROOT)
    digest = sha256(archive.read_bytes()).hexdigest()
    (out / (name + "-SHA256.txt")).write_bytes(f"{digest}  {archive.name}\r\n".encode())
    print(f"{digest}  {archive.name}")
    with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as stream:
        print(f"name={name}", file=stream)


if __name__ == "__main__":
    package()
