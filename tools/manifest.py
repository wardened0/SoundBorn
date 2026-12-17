"""Run after rebuilding the trusted recognition helper, before building the player."""
import hashlib
from pathlib import Path
import sys
root = Path(__file__).resolve().parents[1]
folder = root / (sys.argv[1] if len(sys.argv)>1 else 'release/SoundBorn/Recognizer')
if not (folder/'Recognizer.exe').is_file():
    raise SystemExit('Build Recognizer first')
lines = [hashlib.sha256(f.read_bytes()).hexdigest()+'  '+f.relative_to(folder).as_posix()
         for f in sorted(folder.rglob('*')) if f.is_file()]
(root/'assets/recognizer.sha256').write_text('\n'.join(lines)+'\n',encoding='utf-8')
