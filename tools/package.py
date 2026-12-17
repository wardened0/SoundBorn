"""Stage the tested, self-contained Windows and source archives."""
from pathlib import Path
import re
import hashlib
import zipfile
import shutil

root = Path(__file__).resolve().parents[1]
version = re.search(r"project\(SoundBorn VERSION ([\d.]+)",(root/"CMakeLists.txt").read_text()).group(1)
dist = root / "release/SoundBorn"
def include(f):
    path=f.relative_to(dist)
    if "Recognizer" in path.parts:
        return True
    if ".vs" in path.parts or "qmltooling" in path.parts or f.name=="qoffscreen.dll":
        return False
    if path.parts[0]=="sqldrivers":
        return f.name=="qsqlite.dll"
    if path.parts[:3]==("qml","QtQuick","Controls") and len(path.parts)>4:
        return path.parts[3] in ("Basic","impl")
    if f.name.startswith("Qt6QuickControls2"):
        return f.name in ("Qt6QuickControls2.dll","Qt6QuickControls2Basic.dll","Qt6QuickControls2BasicStyleImpl.dll","Qt6QuickControls2Impl.dll")
    return f.suffix.lower() not in (".pdb",".qmltypes",".lib",".exp",".ilk")
for name in ("SoundBorn.exe", "tag.dll", "Qt6Quick.dll", "platforms/qwindows.dll",
             "sqldrivers/qsqlite.dll", "multimedia/ffmpegmediaplugin.dll",
             "Recognizer/Recognizer.exe","Qt6MultimediaQuick.dll","qml/QtMultimedia/quickmultimediaplugin.dll","qml/QtQuick/Effects/effectsplugin.dll", "msvcp140.dll", "licenses/LGPL-3.0-only.txt"):
    if not (dist / name).is_file():
        raise FileNotFoundError(name)
shutil.copytree(root/"licenses",dist/"licenses",dirs_exist_ok=True)
shutil.copy2(root/"START.txt",dist/"START.txt")
shutil.copy2(root/"LICENSE",dist/"LICENSE")
shutil.copy2(root/"THIRD_PARTY.md",dist/"licenses/THIRD_PARTY.md")
files = [root/n for n in ("LICENSE","README.md","START.txt","THIRD_PARTY.md","CMakeLists.txt",".gitignore","build.cmd")]
for folder in ("assets","tools","tests","src","qml","installer","licenses"):
    files.extend(f for f in (root/folder).rglob("*") if f.is_file() and "__pycache__" not in f.parts)
hashes = []
for name,base,content in [
        (f"SoundBorn-{version}-win-x64.zip",dist,sorted(f for f in dist.rglob("*") if include(f))),
        (f"SoundBorn-{version}-source.zip",root,files)]:
    path = root / "release" / name
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED, compresslevel=2) as z:
        for f in content:
            if not f.is_file():
                continue
            if f.suffix.lower() in (".sqlite",".db",".log",".wav",".mp3",".env") or f.name in ("library.json","client","wave.json"):
                raise RuntimeError(f"Unexpected data file: {f.name}")
            z.write(f,Path("SoundBorn")/f.relative_to(base))
    with zipfile.ZipFile(path) as z:
        if z.testzip() is not None:
            raise RuntimeError("Archive check failed")
    hashes.append(hashlib.sha256(path.read_bytes()).hexdigest()+"  "+name)
    print(name,path.stat().st_size)
(root/f"release/SHA256SUMS-{version}.txt").write_text("\n".join(hashes)+"\n", encoding="ascii")
