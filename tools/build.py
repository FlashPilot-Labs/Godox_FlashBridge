"""Build FlashBridge in place using PlatformIO. Does not open any serial port."""
from pathlib import Path
import os
import subprocess
import sys

root = Path(__file__).absolute().parent.parent
local = root / ".local"
local.mkdir(exist_ok=True)
env = os.environ.copy()
env.update(PYTHONUTF8="1", PYTHONIOENCODING="utf-8",
           PYTHONDONTWRITEBYTECODE="1",
           PLATFORMIO_SETTING_ENABLE_TELEMETRY="false",
           IDF_COMPONENT_CACHE_PATH=str(local/"components"))
if os.name == 'nt' and str(root).startswith('\\\\'):
    raise SystemExit('Open FlashBridge using its mapped drive letter.')
cmd = ["pio", "run", "-d", "firmware", "-e", "n16r8"]
for attempt in range(2):
    with (local/"platformio.log").open("wb") as log:
        proc = subprocess.Popen(cmd, cwd=root, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        for line in proc.stdout:
            log.write(line)
            print(line.decode("utf-8", "replace").rstrip(), flush=True)
        code = proc.wait()
    if not code:
        break
    # Native Windows CMake may generate a non-UTF-8 Ninja file on a mapped drive.
    # The pre-build hook normalizes existing generated files on a second pass.
    if b"UnicodeDecodeError" not in (local/"platformio.log").read_bytes():
        sys.exit(code)
sys.exit(code)
