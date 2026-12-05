# MINIMAL-Desktop

A native Windows 11 wallpaper app with a live weekday, date, and clock. Includes a Minimal Waves preset, image and video wallpaper support, and a tray menu for editing settings.

## Build and run

Install Visual Studio 2026 with Desktop development with C++, CMake tools, and a current Windows SDK containing the Media Foundation hardware-only transform API. The project has been built with SDK 10.0.28000.0.

From Developer PowerShell in this folder:

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release --parallel
.\build\Release\QuietDesktop.exe
```

The first configure downloads nlohmann/json. Open the QuietDesktop tray menu to edit and reload config.json. Use clockXPercent and clockYPercent to move the clock group. Both default to 50. Install Anurati and Quicksand separately to match the preset typography. Windows uses fallback fonts if they are unavailable.

MP4 and WebM playback require Windows 11 25H2 or newer and a matching hardware decoder. QuietDesktop pauses video on battery, in fullscreen, or when the desktop is covered. Wallpaper attachment uses an undocumented Explorer window layout and may vary with Windows updates.

Run Measure-Idle.ps1 to measure process CPU and memory on your machine.
