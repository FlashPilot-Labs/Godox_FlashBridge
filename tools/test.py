"""Run FlashBridge host tests on Windows or Linux. No hardware is accessed."""
from pathlib import Path
import os
import subprocess
import sys


ROOT = Path(__file__).absolute().parents[1]


def run(*args):
    subprocess.run(args, cwd=ROOT, check=True)


def main():
    out = ROOT / ".local" / "tests"
    out.mkdir(exist_ok=True, parents=True)
    cases = {
        "model": ["model"],
        "preset": ["preset", "hotspot"],
        "hotspot": ["hotspot"],
        "upgrade": ["model", "upgrade"],
        "slots": ["model", "slots"],
    }
    for name, modules in cases.items():
        binary = out / ("test_" + name + (".exe" if os.name == "nt" else ""))
        sources = [f"firmware/src/{module}.c" for module in modules]
        libs = []
        if name in ("slots", "upgrade"):
            libs.append("-lcrypto")
            if os.name == "nt":
                libs += ["-lws2_32", "-lgdi32", "-lcrypt32"]
        run("gcc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
            "-finput-charset=utf-8", "-fexec-charset=utf-8", "-Ifirmware/src",
            f"tests/test_{name}.c", *sources, "-o", binary, *libs)
        run(binary)
    run("node", "tests/test_upload.js")
    run("node", "tests/test_sync.js")
    run(sys.executable, "-B", "tests/test_preview.py")


if __name__ == "__main__":
    main()
