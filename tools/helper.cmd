@echo off
cd /d "%~dp0.."
python -m PyInstaller --onedir --noconfirm --console --name Recognizer --collect-all shazamio --collect-all shazamio_core --collect-submodules yt_dlp --exclude-module PySide6 --exclude-module numpy --exclude-module matplotlib --distpath release\SoundBorn --specpath work --workpath work\helper tools\recognize.py
exit /b %errorlevel%
