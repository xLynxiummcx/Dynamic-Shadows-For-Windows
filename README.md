# Dynamic Shadows for Minecraft Bedrock on Windows

Experimental terrain shadow mod for **Minecraft**. This is a port of [dynamicShadows](https://github.com/fairytail-s/Dynamic-Shadows) for windows. Tested on **Minecraft 1.26.71**.

## Recommended installation

1. Download **`DynamicShadows-2.11.0-Setup.exe`** from **GitHub Releases**. This single file includes the loader and Dynamic Shadows.
2. Close Minecraft and run the installer. It looks for the GDK installation under `XboxGames`. If needed, click **Browse** and select `Minecraft.Windows.exe`.
3. Click **Install**, review the files and confirm. Setup places `WINHTTP.dll` beside the game executable and `DynamicShadows.dll` in `mods`. It preserves your settings and other mods.
4. Launch Minecraft. Enter a world, wait a few seconds for shader compilation, then press **F8** and check for **Terrain detected**.

The installer and loader are unsigned. The loader runs DLLs in the game's `mods` folder at startup. Use only files you trust.

### Manual installation and shader tools

If you already use a compatible loader, download `DynamicShadows-2.11.0-Windows-x64.zip`. Close the game, back up any previous `DynamicShadows.dll` outside the mods folder and copy the new DLL into `mods`. The ZIP excludes the loader.

**Shader developers** can find `profile_check.exe`, the [terrain guide](SHADER-AUTHORS.md) and [example INIs](examples/) in the ZIP. Start with automatic detection.

### Updates and removal

Run setup again to update. It skips identical files and saves replacements under `%LOCALAPPDATA%\DynamicShadows\Backups`. To roll back, close Minecraft and restore the original files to their matching paths. To uninstall, remove `mods\DynamicShadows.dll`. Keep the loader if other mods need it. If setup replaced a previous loader, restore it from the backup.

RTX and Vibrant Visuals are unsupported. Shadows cover submitted terrain geometry. Culled chunks may leave gaps and cached shadows may briefly persist after edits. Entities, hands and translucent casters are outside this build.

## Settings

Press **F8** while Minecraft has focus. Open the pause menu first if the game captures your mouse. Choose **Apply & save** to write `%LOCALAPPDATA%\DynamicShadows.ini` and resume rendering to see changes. F8 or Esc hides the panel. Reset on the GUI tab affects only the panel. On other tabs it loads all defaults.

Use Tab or Shift+Tab to switch pages, Up/Down to select a row, Left/Right to adjust it, Space to toggle and Enter to apply. Turn off Follow day cycle to edit Fixed elevation.

The DLL uses Balanced defaults with no file. For manual edits, copy DynamicShadows.ini to %LOCALAPPDATA%\DynamicShadows.ini if needed and restart Minecraft after edits. Use decimal points. Boolean switches accept 0 or 1. The panel rewrites this file with explicit resolution and distance values. Remove both overrides if you want to change only the preset number by hand.

| preset | Quality | Map size | Radius in blocks |
|---|---|---:|---:|
| 0 | Performance | 1024 | 56 |
| 1 | Balanced | 1536 | 80 |
| 2 | High | 2048 | 96 |
| 3 | Ultra | 3072 | 128 |

Remove the leading semicolon on shadow_res or shadow_distance to override the preset. Larger radii reduce detail at a given resolution. Strength, RGB tint, cave_fade, light_fade and fog_fade range from 0 to 1. shadow_softness ranges from 0.25 to 3. Raise depth_bias if flat surfaces show speckles.

Pack authors can override individual shadow settings using a [pack INI](examples/DynamicShadows.ini). F8 always edits global preferences. The global off switch takes priority.

## Troubleshooting

| Symptom | What to check |
|---|---|
| Waiting for terrain | Enter a world, wait for compilation, then try stock terrain with custom packs disabled after a restart. |
| No recent sky or stationary shadows | Disable Follow day cycle and set a fixed elevation. Check the pack's terrain clock or sky draw. |

For bug reports, include the game version, graphics mode, DLL combination, pack and subpack, steps to reproduce and relevant log lines. Remove personal paths. See [renderer notes](docs/RENDERER.md) for detection, caching, depth fallback and pack-specific limitations.

## Build, test and package

Use Windows x64, CMake 3.22 or newer, Visual Studio C++ tools with C++17 support and a Windows SDK. Run from the source root in PowerShell.

~~~powershell
cmake -S . -B out -A x64
cmake --build out --config Release
ctest --test-dir out -C Release --output-on-failure
cpack --config out/CPackConfig.cmake -C Release -B release
.\installer\build.ps1 -Loader "$env:USERPROFILE\Downloads\WINHTTP.dll"
~~~

The last command requires the separately supplied loader with the SHA-256 pinned in the build script. It builds and tests the recommended EXE. The installer, manual ZIP and checksums go in `release/`. See [release notes](RELEASE-NOTES.md) for the asset list. The automated tests use D3D11 WARP and synthetic fixtures. Check appearance and performance in Minecraft before publishing.

## License

This port adapts Dynamic-Shadows (Sun.cpp, Sun.hpp, settings and lighting behavior) and the local CustomBuffers11 renderer (Direct3D dispatch, shader profiles, terrain replay and shadow filtering). Both projects carry the same MIT license reproduced in [LICENSE](LICENSE).
