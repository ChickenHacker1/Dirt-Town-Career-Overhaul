"""Build the distribution from the tested Save Manager DLL and its public files."""
from pathlib import Path
import hashlib
import re
import zipfile

root = Path(__file__).resolve().parent
package = root / "package" / "save_manager"
manifest = (package / "mod.toml").read_text(encoding="utf-8")
version = re.search(r'^version = "([0-9.]+)"', manifest, re.MULTILINE)[1]
assert f'version[] = "{version}"' in (root / "mod.cpp").read_text(encoding="utf-8")
files = {name: package / name for name in (
    "save_manager.dll", "mod.toml", "save_manager_api.h",
    "new_save_api.h", "IMGUI-LICENSE.txt", "LICENSE")}
for name in ("README.md", "CHANGELOG.md", "API.md", "MIGRATION.md", "SAVE-FORMAT.md"):
    files[name] = root / name
assert version in files["README.md"].read_text(encoding="utf-8")
assert version in files["CHANGELOG.md"].read_text(encoding="utf-8")
dll = files["save_manager.dll"].read_bytes().lower()
for label in (b"linked saves", b"linked save", b"linked run", b"finish linking", b"cancel linking",
              b"create new group", b"existing group", b"manage run", b"archived runs"):
    assert label not in dll, f"Development text found in release DLL: {label!r}"
path = root / f"Save-Manager-{version}.zip"
prefix = "mods/save_manager/"
with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
    for name, src in files.items():
        archive.write(src, prefix + name)
with zipfile.ZipFile(path) as archive:
    assert archive.testzip() is None
    assert set(archive.namelist()) == {prefix + name for name in files}
    for name, src in files.items():
        assert archive.read(prefix + name) == src.read_bytes()
print(f"{path.name} verified {len(files)} files, SHA256 {hashlib.sha256(path.read_bytes()).hexdigest()}")
