@echo off
cd /d "%~dp0" || exit /b 1
if exist "Spectator.ini" (
    > "Spectator.ini" echo [Display]
    >> "Spectator.ini" echo Open=0
)
start "" /d "%~dp0" "%~dp0KaneLynch2VRSettings.exe" --settings
