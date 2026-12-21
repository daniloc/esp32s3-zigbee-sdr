# Build the radio driver only, with its SRAM placement checks.
import hashlib
from pathlib import Path
Import("env")
cache = Path(env.subst("$PROJECT_DIR")) / ".cache"
root = cache / "NoModem"
rf = cache / "librftest.a"
if not root.is_dir() or not rf.is_file():
    raise RuntimeError("Run ./setup.sh before building")
if hashlib.sha256(rf.read_bytes()).hexdigest() != "c54d142239363adef6d7675b2ce7f7592696ed69c92f89e1628d119bfc0becad":
    raise RuntimeError("Unexpected ESP32-S3 RF library checksum")
sdr = root / "components/esp_sdr"
os_dir = root / "components/sdr_os"
env.Append(CPPPATH=[str(p) for p in (sdr / "include", os_dir / "include", root / "third_party/esp-sdr")])
env.Append(LINKFLAGS=["-T" + str(sdr / "radio_guard.ld")])
env.Append(CFLAGS=["-include", str(cache.parent / "idf53.h")])
env.BuildSources("$BUILD_DIR/radio", str(sdr / "src"))
env.BuildSources("$BUILD_DIR/os", str(os_dir), src_filter=["+<sdr_os.c>"])
env.Prepend(LIBS=[env.File(str(rf))])
