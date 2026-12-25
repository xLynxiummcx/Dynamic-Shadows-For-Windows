# Dynamic Shadows for Minecraft Bedrock

Terrain casts shadows that follow the sun and moon. Use **F8** to change their distance, softness, color and direction while you play. You can use the built-in terrain or a compatible Windows shader pack.

**2.12.0-preview** · Windows x64 · Minecraft Bedrock GDK 1.26.50+ · Direct3D 11 and experimental Direct3D 12

[Install](#recommended-installation) · [Tune shadows](#settings) · [Troubleshoot](#troubleshooting) · [Develop a shader pack](SHADER-AUTHORS.md) · [Changelog](CHANGELOG.md)

> Use standard graphics. See the [D3D12 preview limits](docs/RENDERER.md#direct3d-12-preview). RTX and Vibrant Visuals are unsupported. This experimental build targets terrain. Entities, first-person hands and translucent blocks do not cast shadows.

## Recommended installation

Using LeviLauncher? [Import the DLL directly](#levilauncher-for-windows) and skip setup.

1. Open [GitHub Releases](https://github.com/xLynxiummcx/Dynamic-Shadows-For-Windows/releases) and download **`DynamicShadows-2.12.0-preview-Setup.exe`** from Assets. The EXE includes everything needed for a new install.
2. Close Minecraft. Run setup and check the folder. If the detected path is wrong or blank, click **Browse** and select the game’s `Minecraft.Windows.exe`.
3. Click **Install**. Review the files setup will add or replace, then confirm.
4. After setup verifies the files, leave it open and launch Minecraft. At the main menu, select **Check load** in setup.

![Setup showing the detected Minecraft folder and the two DLLs it installs](docs/setup.png)

Setup and the loader are unsigned. The loader runs DLLs in the game’s `mods` folder at startup. Only use mods you trust.

**Check it in a world.** Stand next to a wall or pillar outdoors during the day. Allow a few seconds for shader compilation, then press **F8**. Look for **Terrain detected** at the top of the panel. If the sun is directly overhead, try the [fixed-light test](#fixed-light-test).

### LeviLauncher for Windows

1. Close Minecraft. Download `DynamicShadows-2.12.0-preview-Windows-x64.zip` from **Releases → Assets** and extract `DynamicShadows.dll` from the top level of the ZIP.
2. In [LeviLauncher](https://levimc.org/LeviLauncher/guide/mods-integrations?platform=windows), select your Minecraft **GDK 1.26.50+** instance. If another loader already loads Dynamic Shadows in this instance, disable that copy first.
3. Click **Import** and select the extracted DLL. Set **Name** to `DynamicShadows` and **Version** to `2.12.0-preview`. LeviLauncher automatically sets **Type** to `preload-native` when you import a DLL.
4. Confirm the import, enable the mod and launch that instance with standard graphics. Direct3D 12 support is experimental. Enter a world, wait a few seconds and press **F8** to check for **Terrain detected**.

This method is unverified in-game. To remove the mod, close Minecraft and remove DynamicShadows in LeviLauncher.

### Already have a loader?

Download `DynamicShadows-2.12.0-preview-Windows-x64.zip` instead. Close the game and back up the old mod outside `mods`. With a compatible loader already installed, copy only `DynamicShadows.dll` into `mods`. The ZIP also contains [shader development tools](SHADER-AUTHORS.md).

The recommended installer creates this layout. The manual ZIP omits the loader.

~~~text
Content/
├── Minecraft.Windows.exe
├── WINHTTP.dll
└── mods/
    └── DynamicShadows.dll
~~~

## Settings

![F8 Quality panel with the Balanced preset selected](docs/quality.png)

If Minecraft captures the mouse, pause first. Click **Apply & save**, then resume the world so the renderer can apply your changes. **F8** or **Esc** hides the panel. It won’t save pending edits.

| What you want | Where to start |
|---|---|
| Better frame rate | **Quality → Fast**. Reduce **Distance** if you only need nearby shadows. |
| Sharper nearby detail | Reduce **Distance** at the same **Resolution**. A larger area spreads the same map over more blocks. |
| Softer edges or lighter shadows | Increase **Quality → Softness** or reduce **Color → Darkness**. |
| Fewer speckles on flat surfaces | Raise **Quality → Depth bias** a little. Lower it if shadows pull away from blocks. |
| Less shadow near torches or inside caves | Increase **Fading → Near lights** or **Underground**. |
| A smaller panel in another corner | Change **GUI → Size** and **Position**. Reset on this tab affects only the panel. On any other tab, Reset loads all defaults. |

| Quality preset | INI value | Shadow map | Radius |
|---|---:|---:|---:|
| Fast | 0 | 1024 × 1024 | 56 blocks |
| Balanced (default) | 1 | 1536 × 1536 | 80 blocks |
| High | 2 | 2048 × 2048 | 96 blocks |
| Ultra | 3 | 3072 × 3072 | 128 blocks |

**Keyboard** — Tab or Shift+Tab changes tabs. Up and Down select a row. Left and Right change a value. Enter applies the changes.

**Manual edits** — Close Minecraft and open `%LOCALAPPDATA%\DynamicShadows.ini`. If it doesn’t exist, save once from F8 or copy the [default INI](DynamicShadows.ini) there. F8 writes explicit `shadow_res` and `shadow_distance` values. Remove both lines to let `preset` control them again.

## Troubleshooting

### Fixed-light test

Open **F8 → Lighting**, turn **Day cycle** off, set **Elevation** to 35° and **Heading** to 90°, then apply. Next, change **Heading** to 270° and apply again. A pillar’s shadow should move to the opposite side. If it does, terrain shadows work. Investigate the pack’s sky or clock, then turn **Day cycle** back on.

| What you see | Next step |
|---|---|
| F8 does nothing | Focus the game. Check the folder layout above and look for `DynamicShadows 2.12.0-preview loaded` in `%LOCALAPPDATA%\DynamicShadows.log`. If the log didn’t update, check the loader and game folder first. |
| **Waiting for terrain** | Normal in menus and when rendering pauses. Resume play and look at nearby blocks. If it persists, disable packs that replace terrain, restart and test again. |
| **Terrain detected / No shadow pass** | D3D12 recognized terrain draws but hasn’t recorded a recent shadow pass. Try standard graphics with stock terrain. Compare 1× and 4× anti-aliasing if available and check the log for `D3D12 terrain pass` before leaving the world. |
| **No recent sky** | Try the fixed-light test. The renderer saw terrain but couldn’t track a recent sky draw or clock. |
| **Pack overrides** | F8 edits global values. The active pack can override individual settings. Your global **Shadows** switch always wins. |
| **D3D12 device unavailable** | Check that Minecraft uses the default adapter. Setup does not switch graphics APIs. Try D3D11 if available. |
| A shadow vanishes when you turn or lingers after an edit | Minecraft can stop drawing hidden chunks. The renderer briefly reuses nearby geometry. See [coverage limits](docs/RENDERER.md#coverage-and-limitations). |

For a bug report, include the game version, F8 status, pack and subpack names, whether the problem occurs with stock terrain, and relevant log lines with personal paths removed.

## Update or uninstall

Run setup again to update. It skips identical files and backs up replacements under `%LOCALAPPDATA%\DynamicShadows\Backups`.

To remove shadows, close Minecraft and choose **Remove mod** in setup. It backs up and removes `mods\DynamicShadows.dll` while keeping `WINHTTP.dll`, settings and other mods. For LeviLauncher, disable or remove the imported mod in the launcher. To roll back an update, restore the backed-up files to their matching paths.

## Project

[Build and test](docs/BUILD.md) · [Renderer notes](docs/RENDERER.md) · [Release notes](RELEASE-NOTES.md)

This Windows port adapts [Dynamic-Shadows](https://github.com/fairytail-s/Dynamic-Shadows) and the CustomBuffers11 renderer. Both projects share the [MIT license](LICENSE).

Dynamic Shadows has been tested on Minecraft **1.26.50** and **1.26.60**. Setup shows a version warning only if Minecraft is older than **1.26.50** or the version cannot be determined.
