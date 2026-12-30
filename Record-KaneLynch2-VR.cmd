@echo off
setlocal
cd /d "%~dp0"
echo Start your VR game. Ctrl+F10 starts recording, Ctrl+F11 saves, Ctrl+F12 exits.
echo Output: "%~dp0recordings"
python -B "%~dp0tools-read\record-vr.py" --package "%~dp0." --manual --hotkeys --fps 60
if errorlevel 1 (
    echo Check Python, FFmpeg, NumPy and SoundCard. See RECORDING.md.
    pause
    exit /b 1
)
