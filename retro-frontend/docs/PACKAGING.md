# AppImage
Layout: `usr/bin/retro-frontend`, `usr/share/retro-frontend/{profiles,themes}`, `AppRun` (exports `RETRO_FE_ASSETS`), `.desktop`, icon.
Build with `appimagetool AppDir out.AppImage`. The AppImage uses the system SDL2 and zlib (SteamOS ships both).
