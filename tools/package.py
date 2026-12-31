"""Verify the ESP32-S3 build and export an offline, merged first-install image."""
import hashlib
from pathlib import Path
import re
import struct
import subprocess
import sys
from zipfile import ZipFile, ZipInfo, ZIP_DEFLATED

root = Path(__file__).absolute().parent.parent
build = root/"firmware"/".pio"/"build"/"n16r8"
release = root/"release"
version = re.search(r'#define FB_VERSION "([0-9.]+)"', (root/"firmware"/"src"/"model.h").read_text()).group(1)
name = f"FlashBridge_ESP32-S3_N16R8_{version}.bin"
files = [(0,build/"bootloader.bin"), (0x8000,build/"partitions.bin"), (0x10000,build/"firmware.bin")]
boot, table, app = [f.read_bytes() for _,f in files]
for image in (boot, app):
    if (image[0] != 0xe9 or image[12:14] != b'\x09\x00' or image[3] >> 4 != 4 or
            image[23] != 1 or hashlib.sha256(image[:-32]).digest() != image[-32:]):
        raise SystemExit("Unexpected chip, flash size, or ESP image digest")
if (len(boot) > 0x8000 or len(table) > 0x1000 or table[128:130] != b'\xeb\xeb' or
        table[144:160] != hashlib.md5(table[:128]).digest() or
        struct.unpack_from("<HBBII",table,96) != (0x50aa,1,0x40,0x410000,0xbf0000) or
        table[108:124].rstrip(b'\0') != b'firmwares' or
        struct.unpack_from("<HBBII",table,64) != (0x50aa,0,0,0x10000,0x400000) or
        len(app) > 0x400000):
    raise SystemExit("Unexpected layout or overlapping partitions")
for asset in (root/"web").rglob("*"):
    if asset.suffix in (".html", ".js", ".json") and asset.read_bytes() + b'\0' not in app:
        raise SystemExit("Embedded asset mismatch: " + asset.name)
for entry in (root/"firmware"/"src").glob('*.[ch]'):
    if entry.stat().st_mtime > files[2][1].stat().st_mtime:
        raise SystemExit("Rebuild before packaging the changed source")
release.mkdir(exist_ok=True)
out = release/name
args = [sys.executable,"-m","esptool","--chip","esp32s3","merge-bin","-o",str(out)]
for offset, file in files:
    args.extend([hex(offset),str(file)])
subprocess.run(args,check=True)
data = out.read_bytes()
if len(data) != 0x10000 + len(app) or any(data[pos:pos+len(b)] != b for (pos,_),b in zip(files,(boot,table,app))):
    raise SystemExit("Merged image did not verify")
for path in (str(Path.home()),str(root),str(root.resolve())):
    if any(path.replace("\\",sep).encode("utf8") in data for sep in ("\\","/")):
        raise SystemExit("Local path in release image")
digest = hashlib.sha256(data).hexdigest()
(release/(name+".sha256")).write_text(f"{digest}  {name}\n", encoding="ascii")
(release/"README.md").write_bytes((root/"docs"/"使用指南.md").read_bytes())
print(f"{name}  {len(data)} bytes  {digest}")
print(f"Remaining app partition: {0x400000 - len(app)} bytes")

# Only these files enter the public kit. Ignore other local release artifacts.
kit = out.with_suffix(".zip")
notices = ("Apache-2.0", "FreeRTOS", "GCC-Runtime-Library-Exception",
           "http-parser", "lwIP", "picolibc", "wpa_supplicant")
entries = {path.name: path for path in (out, release/(name+".sha256"), release/"README.md")}
entries.update({key: root/key for key in ("LICENSE", "THIRD_PARTY.md")})
for notice in notices:
    key = f"docs/licenses/{notice}.txt"
    entries[key] = root/key
with ZipFile(kit, "w") as z:
    for key, path in entries.items():
        # Stable timestamps and member names, independent of the build directory.
        z.writestr(ZipInfo(key), path.read_bytes(), compress_type=ZIP_DEFLATED, compresslevel=9)
with ZipFile(kit) as z:
    if z.testzip() or z.namelist() != list(entries) or z.read(name) != data:
        raise SystemExit("Public kit verification failed")
kit_hash = hashlib.sha256(kit.read_bytes()).hexdigest()
(release/(kit.name+".sha256")).write_text(f"{kit_hash}  {kit.name}\n", encoding="ascii")
print(f"{kit.name}  {kit.stat().st_size} bytes  {kit_hash}")
