# Dynamic Shadows 2.12.0-preview for Windows x64

Experimental terrain shadows for Minecraft Bedrock GDK **1.26.50+** with standard graphics. The same DLL now handles D3D11 and experimental D3D12. D3D12 requires direct terrain draws and supports single-sample and multisampled terrain targets. D3D12 appearance and performance remain unverified in-game.

Dynamic Shadows has been tested on Minecraft **1.26.50** and **1.26.60**. Setup shows a version warning only if Minecraft is older than **1.26.50** or the version cannot be determined.

## What's new

- Added experimental DX12 shadows, including support for MSAA and sky draws recorded separately from terrain.
- Improved terrain detection, shadow stability on flat ground, and depth checks that keep shadows behind foreground blocks.
- Reduced GPU work in both DX11 and DX12 while keeping the existing resolution and softness settings.
- Added **Check load** and **Remove mod** to setup. LeviLauncher users can import the DLL directly.

## Recommended download

**Download `DynamicShadows-2.12.0-preview-Setup.exe` from Assets.** This is the only download needed for a new installation.

1. Close Minecraft and run setup.
2. Check the detected folder or select `Minecraft.Windows.exe` with **Browse**.
3. Click **Install** and confirm the file list.
4. Once setup verifies the files, launch Minecraft and select **Check load** in setup at the main menu.
5. Enter a world and press **F8** to configure shadows.

Setup installs `WINHTTP.dll` beside Minecraft and `mods\DynamicShadows.dll`. It skips identical files, backs up replaced files under `%LOCALAPPDATA%\DynamicShadows\Backups` and leaves other mods and settings alone. The installer and loader are unsigned. The loader runs DLLs in `mods` at startup, so use only trusted mods.

## LeviLauncher for Windows

Skip setup and extract `DynamicShadows.dll` from `DynamicShadows-2.12.0-preview-Windows-x64.zip`. Close Minecraft and disable any other copy of the mod in the same instance. In [LeviLauncher](https://levimc.org/LeviLauncher/guide/mods-integrations?platform=windows), select a GDK 1.26.50+ instance and **Import** the DLL as `DynamicShadows`, version `2.12.0-preview`. LeviLauncher automatically sets the DLL type to `preload-native`. Enable the mod, launch the instance and press **F8** in a world to verify. This method is unverified in-game. Use LeviLauncher to disable or remove the mod.

## Other assets

- `DynamicShadows-2.12.0-preview-Windows-x64.zip` contains the mod DLL, shader profile checker, guides, examples, settings and license. Manual installation requires an existing compatible loader.
- The matching `.sha256` files let you check downloads with PowerShell's `Get-FileHash`.
- Source archives are for developers. The external loader is excluded.

RTX and Vibrant Visuals are unsupported. To uninstall, close Minecraft and select **Remove mod** in setup. The loader, settings and other mods stay in place.
