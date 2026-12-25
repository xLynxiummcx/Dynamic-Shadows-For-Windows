# Build Dynamic Shadows on Windows

Use Windows x64 with Visual Studio C++ tools, a Windows SDK and CMake 3.22 or newer. The renderer uses C++17. Run these commands in PowerShell from the directory containing `CMakeLists.txt`.

## Build and test

~~~powershell
cmake -S . -B out -A x64
cmake --build out --config Release
ctest --test-dir out -C Release --output-on-failure
~~~

The standalone repository runs four checks. `d3d12_terrain` checks seventeen frames on D3D12 WARP, including an offset viewport, two depth prepass variants and a 4× MSAA sky-clock frame followed by a single-sample frame. Two low-sun tests check flat ground for false shadows with and without MSAA. Additional frames check foreground occlusion, shadow edge stability under fractional camera motion and a back-facing wall. `renderer` renders scenes using D3D11 WARP, `shader_profiles` checks detection and profile parsing, and `pack_examples` reads the example INIs. Check appearance and frame rate separately in Minecraft.

To test shader pipeline creation against an installed game, pass its materials folder to the test. Omit `hardware` to run on WARP. The pixel checks use synthetic geometry.

~~~powershell
out/Release/d3d12_test.exe "C:/XboxGames/Minecraft for Windows/Content/data/renderer/materials" hardware
~~~

## Comparing terrain GPU time

Run the benchmarks separately on the same adapter. Use `0.85` for default softness and `1.5` for the wider filter.

~~~powershell
out/Release/renderer_test.exe bench 0.85
out/Release/d3d12_test.exe "C:/XboxGames/Minecraft for Windows/Content/data/renderer/materials" hardware bench 0.85
~~~

Both tests draw a floor and a raised square at 1920×1080 with a 1536² shadow map, a 16-block shadow distance and fixed lighting. They measure the GPU time from the first terrain draw through the final shadow blend and report the full-screen resolve separately. Results are in microseconds over 101 samples after 20 warmup runs. DX11 skips disjoint timestamps. DX12 replays a recorded command list and disables the debug layer. Append a file path after either softness value to save the last frame as raw RGBA8 for pixel comparisons.

The DX11 test uses the scene depth path. The renderers have different depth formats and filtering features. These tests exclude CPU recording, world streaming and the rest of the game. Run the normal tests separately for pixel checks.

| Output in `out\Release` | Use |
|---|---|
| `DynamicShadows.dll` | Load from the game’s mods directory. |
| `profile_check.exe` | [Check a Windows shader pack](../SHADER-AUTHORS.md). |
| `material_test.exe` | Inspect a local `RenderChunk.material.bin` and compile supported stages on WARP. See [renderer notes](RENDERER.md). |

## Reproduce the profile example

The profile test writes a synthetic material under `out\profile-test`. Make a scratch pack so the test’s higher-priority profile won’t override your edits.

~~~powershell
$pack = Join-Path $env:TEMP ([guid]::NewGuid().ToString())
$materials = New-Item -ItemType Directory -Path "$pack\renderer\materials" -Force
Copy-Item 'out\profile-test\renderer\materials\RenderChunk.material.bin' $materials.FullName
.\out\Release\profile_check.exe --auto "$pack"
~~~

Create a replay profile using the detected fields and check it.

~~~powershell
@(
    '[Terrain]'
    'version=1'
    'mode=replay'
    'camera=combined'
    'world=PACKPOS2'
    'uv=TEXCOORD6'
    'light=LIGHT3'
) | Set-Content -LiteralPath "$pack\shadowRender.ini" -Encoding ascii
.\out\Release\profile_check.exe "$pack"
~~~

Expect one matching vertex program, one pixel program and zero unmatched programs. The fixture exercises the checker only. It is not a playable resource pack.

## Package a release

~~~powershell
cpack --config out/CPackConfig.cmake -C Release -B release
~~~

This produces the manual ZIP and its SHA-256 file under `release\`. Extract the ZIP before testing the checker or opening the documentation.

The recommended installer is built separately. Supply the matching external loader and use the [installer build instructions](../installer/README.md). Check the [release asset list](../RELEASE-NOTES.md) before publishing.

[Player setup](../README.md) · [Shader author guide](../SHADER-AUTHORS.md)
