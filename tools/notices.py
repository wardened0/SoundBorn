"""Collect notices from the same environment used to build the helper."""
from pathlib import Path
from importlib.metadata import distributions
from urllib.request import urlopen
import shutil
import sys
import os

root = Path(__file__).resolve().parents[1]
output = Path((root/"work/release-runtime.txt").read_text(encoding="utf-8")) / "licenses"
output.mkdir(exist_ok=True, parents=True)
qt = Path(os.environ.get("QTDIR", root / "work/Qt/6.8.3/msvc2022_64"))
for name in ['LGPL-3.0-only.txt','GPL-3.0-only.txt']:
    with urlopen('https://raw.githubusercontent.com/qt/qtbase/v6.8.3/LICENSES/'+name, timeout=30) as f:
        (output/name).write_bytes(f.read())
for package in ['qtbase','qtdeclarative','qtmultimedia','qtsvg','qtimageformats']:
    for path in (qt/'sbom').glob(package+'-*.spdx.json'):
        shutil.copy2(path,output)
build = root / os.environ.get("SB_BUILD","work/build-220") / "_deps"
for name in ['COPYING.LGPL','COPYING.MPL']:
    shutil.copy2(build/'taglib-src'/name,output/('TagLib-'+name))
shutil.copy2(build/'utfheaders-src/LICENSE',output/'utfcpp.txt')
shutil.copy2(Path(sys.base_prefix)/'LICENSE.txt',output/'Python.txt')
shutil.copy2(root/'THIRD_PARTY.md',output)
for d in distributions():
    if d.name.lower() in ('pip','altgraph','pefile','pyinstaller-hooks-contrib'):
        continue
    for f in d.files or []:
        if '.dist-info' in str(f) and any(k in f.name.lower() for k in ('license','notice','copying','authors')):
            shutil.copy2(d.locate_file(f),output/(d.name+'-'+d.version+'-'+f.name))
print('Notices:',len(list(output.iterdir())))
