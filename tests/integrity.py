"""Check that the helper won't start after a changed file, using a disposable installation."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

root=Path(__file__).resolve().parents[1]
src=Path(os.environ["SOUNDBORN_TEST_EXE"]).parent if "SOUNDBORN_TEST_EXE" in os.environ else Path((root/"work/test-runtime.txt").read_text(encoding="utf-8"))
with tempfile.TemporaryDirectory(dir=root/"work") as d:
    target=Path(d)/"SoundBorn"
    shutil.copytree(src,target)
    with (target/"Recognizer/_internal/shazamio/api.py").open("ab") as f:
        f.write(b"\n# test-only change\n")
    env=dict(os.environ,QT_QPA_PLATFORM="offscreen",QT_QUICK_BACKEND="software",QT_FORCE_STDERR_LOGGING="1")
    r=subprocess.run([target/"SoundBorn.exe","--verify","5","--integrity-test"],cwd=d,env=env,capture_output=True,timeout=20)
    assert r.returncode==0 and b"integrity OK" in r.stderr, (r.returncode,r.stderr[-250:])
    print("Changed helper rejected")
