"""Keep this project's mapped Windows drive in the PlatformIO build process.

IDF 6's builder resolves source names to UNC shares before calling GCC. With
non-ASCII share names this loses both the UNC prefix and native characters.
No config files or packages outside this project are changed.
"""
import os
import json
from pathlib import Path

Import("env")

project = os.path.abspath(env.subst("$PROJECT_DIR"))
realpath = os.path.realpath
share = realpath(project)

if os.name == "nt" and share.startswith("\\\\") and not project.startswith("\\\\"):
    def mapped_realpath(path, *args, **kwargs):
        resolved = realpath(path, *args, **kwargs)
        if isinstance(resolved, str) and (resolved == share or resolved.startswith(share + "\\")):
            return project + resolved[len(share):]
        return resolved

    os.path.realpath = mapped_realpath

    # Windows Ninja can emit a legacy code page, while PlatformIO reads UTF-8.
    # On such a first configure, rerun the build to convert this generated file.
    ninja = Path(env.subst("$BUILD_DIR")) / "build.ninja"
    if ninja.is_file():
        data = ninja.read_bytes()
        try:
            data.decode("utf-8")
        except UnicodeDecodeError:
            ninja.write_bytes(data.decode("mbcs").encode("utf-8"))

    # Managed-component include paths in the local CMake file API also use
    # UNC names. Use the same drive as the rest of this project.
    api = ninja.parent / ".cmake" / "api" / "v1" / "reply"
    unc = json.dumps(share.replace(os.sep, "/"))[1:-1]
    drive = project.replace(os.sep, "/")
    for pattern in ("target-__idf_src-*.json", "target-__idf_espressif__usb-*.json"):
        for target in api.glob(pattern):
            original = target.read_text(encoding="utf-8")
            mapped = original.replace(unc, drive)
            if mapped != original:
                target.write_text(mapped, encoding="utf-8")
