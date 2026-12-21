"""Exercise the actual packaged executable, always with an isolated test library."""
from pathlib import Path
import os, re, subprocess, sys
root=Path(__file__).resolve().parents[1]
exe=Path(os.environ["SOUNDBORN_TEST_EXE"]) if "SOUNDBORN_TEST_EXE" in os.environ else Path((root/"work/test-runtime.txt").read_text(encoding="utf-8"))/"SoundBorn.exe"
cwd=root/"work"
cwd.mkdir(exist_ok=True)
env=dict(os.environ,QT_QPA_PLATFORM="offscreen",QSG_RHI_BACKEND="software",
         QT_QUICK_BACKEND="software",QT_FORCE_STDERR_LOGGING="1",QT_LOGGING_RULES="qt.multimedia.ffmpeg.*=false")
for name in sys.argv[1:] or list("01234567"):
    args=["--"+name+"-test"] if name in ("online","seek","local","caption","fragment","more","release") else ["--verify",name]
    test_env=dict(env, QT_QPA_PLATFORM="windows") if name == "caption" else env
    if name == "14" and os.environ.get("SB_GPU"):
        test_env=dict(os.environ,QT_QPA_PLATFORM="windows",QT_FORCE_STDERR_LOGGING="1")
    p=subprocess.run([exe,*args],cwd=cwd,env=test_env,capture_output=True,timeout=110)
    raw=p.stdout+p.stderr
    try: output=raw.decode("utf8")
    except UnicodeDecodeError: output=raw.decode("cp1251","replace")
    log=re.sub(r"https?://\S+", "[URL]",output)
    bad=[line[:245] for line in log.splitlines() if any(x in line for x in ("qrc:","Error","failed","search ","warning","frame-ms","fragment","startup-ms","probe","cache-ms","caption","QObject","QThread"))]
    print(name,hex(p.returncode),*bad[-16:],sep="\n",flush=True)
    if p.returncode:
        print(log[-1200:])
        sys.exit(1)
    if any(warning in log for warning in ("qrc:", "QObject::", "QThread:")):
        sys.exit(2)
    if name in ("seek", "local") and "probe OK" not in log:
        sys.exit(3)
    if name == "caption" and re.findall(r"caption (#[0-9a-f]{6}) 0\b", log) != [
            "#000000", "#336699", "#336699", "#000000"]:
        sys.exit(4)
