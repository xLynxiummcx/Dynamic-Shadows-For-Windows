# Dynamic Shadows 2.11.0 for Windows x64

Experimental terrain shadows for Minecraft Bedrock GDK **1.26.71.1** with Direct3D 11 and standard graphics.

## Recommended download

**Download `DynamicShadows-2.11.0-Setup.exe` from Assets.** This is the only download needed for a new installation.

1. Close Minecraft and run setup.
2. Check the detected folder or select `Minecraft.Windows.exe` with **Browse**.
3. Click **Install** and confirm the file list.
4. Enter a world and press **F8** to configure shadows.

Setup installs `WINHTTP.dll` beside Minecraft and `mods\DynamicShadows.dll`. It skips identical files, backs up replaced files under `%LOCALAPPDATA%\DynamicShadows\Backups` and leaves other mods and settings alone. The installer and loader are unsigned. The loader runs DLLs in `mods` at startup, so use only trusted mods.

## Other assets

- `DynamicShadows-2.11.0-Windows-x64.zip` contains the mod DLL, shader profile checker, guides, examples, settings and license. Manual installation requires an existing compatible loader.
- The matching `.sha256` files let you check downloads with PowerShell's `Get-FileHash`.
- Source archives are for developers. The external loader is excluded.

RTX and Vibrant Visuals are unsupported. To remove shadows, close Minecraft and remove `mods\DynamicShadows.dll`. Keep the loader if other mods use it.
