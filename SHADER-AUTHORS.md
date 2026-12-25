# Add Dynamic Shadows support to a Bedrock shader pack

Start with your compiled Windows `RenderChunk.material.bin`. Dynamic Shadows reads the terrain shaders already in that file. **If the shadows look right, you can ship your pack unchanged.**

## Testing a Direct3D 12 pack

Start with standard graphics and a solid pillar on flat terrain. Disable **Day cycle** in F8, change the heading by 180° and check that the shadow changes sides. Repeat with your pack enabled. Check the [renderer log](docs/RENDERER.md#direct3d-12-preview) after each run.

The D3D12 preview matches standard terrain layouts and reads shader metadata from Windows materials for DXIL variants. Keep the original position, UV and instance transforms. A waving plant can cast a static shadow because the caster reads the original mesh. Cutouts use the standard atlas alpha test. Custom discard rules can leave a solid silhouette.

The checker, varying mappings and replay modes below describe D3D11. A passing profile check cannot confirm D3D12 compatibility.

| What are you trying to do? | Start here |
|---|---|
| Check whether an existing pack works | [Inspect the material](#1-inspect-the-material) |
| Change the look without touching shader code | [Pack settings](#pack-settings) |
| Fix shadows that slide or repeat across chunks | [Map your varyings](#2-map-your-varyings) |
| Preserve a custom alpha test or work without world position | [Depth mode](#depth-mode) |
| Fix a light direction that freezes or jumps | [Camera and time](#camera-and-time) |
| Find out why the game ignores an INI | [Discovery and priority](#discovery-and-priority) |

## 1. Inspect the material

Download and extract **`DynamicShadows-2.12.0-preview-Windows-x64.zip`**. The installer installs the mod. The ZIP contains the checker and examples. Open PowerShell in the folder containing `profile_check.exe`.

Your pack must be extracted too. The two INIs below are optional and independent.

~~~text
MyPack/
├── manifest.json
├── DynamicShadows.ini       # Appearance overrides
├── shadowRender.ini         # Terrain layout
└── renderer/
    └── materials/
        └── RenderChunk.material.bin
~~~

Set `$pack` to the folder containing your manifest. Keep this PowerShell window open for the following steps.

~~~powershell
$pack = 'C:\MyPack'
Test-Path "$pack\renderer\materials\RenderChunk.material.bin"
.\profile_check.exe --auto "$pack"
~~~

The first command after the assignment should print `True`. The `--auto` flag ignores manual profiles **for this check only**. Minecraft still reads installed profiles at startup.

Here’s the output from the project’s [test material](docs/BUILD.md#reproduce-the-profile-example). Your counts and semantic names will differ.

~~~text
camera=combined world=PACKPOS2 uv=TEXCOORD6 light=LIGHT3 fog=none
Automatic terrain VS 1, candidate PS 1, depth fallbacks 0
Automatic inspection complete
~~~

- **VS** counts recognized replay vertex programs. **PS** counts candidate pixel programs. Built-in layouts may print counts without a mapping.
- **Depth fallbacks** means the renderer can try reconstructing positions from depth. A successful automatic check can have zero replay programs.
- **No usable programs** means you should check that the material contains Windows Shader Model 5 bytecode and a supported [camera layout](#camera-and-time). A profile cannot supply missing bytecode.

Try the pack in a world before adding an INI. For example, Newb x Horizon 15.24 already maps `WPS0`, `TEXCOORD0`, `TEXCOORD1` and `COLOR2.w` automatically. A manual profile can override pack-specific sun behavior.

## 2. Map your varyings

Use **replay** if the vertex shader exports camera-relative position, atlas UVs and block/sky light. Dynamic Shadows uses these values to draw terrain into the shadow map and apply shadows to visible blocks.

### From varying.def.sc to shadowRender.ini

Suppose your `varying.def.sc` contains these declarations, as in the base IzH RD Reimagined 2.0 layout.

~~~glsl
vec3 v_worldPos  : TEXCOORD4;
vec2 v_texcoord0 : TEXCOORD0;
vec2 v_texcoord1 : TEXCOORD1;
vec4 v_fog       : COLOR2;
~~~

Trace the assignments in your vertex shader first. The name `v_worldPos` alone cannot tell you which coordinate space it uses.

| Profile key | What the vertex shader must write | In this example |
|---|---|---|
| `world` | XYZ in blocks, relative to the camera, after section or instance transforms and animation, before projection | `v_worldPos.xyz` |
| `uv` | XY used to sample the block atlas. Replay tests alpha at texture and sampler slots `t1/s1`. | `v_texcoord0.xy` |
| `light` | Block light in X and sky light in Y, each from 0 to 1 | `v_texcoord1.xy` |
| `fog` | Optional float4 with fog coverage in W, from clear (0) to fully fogged (1) | `v_fog.w` |

Copy [replay.ini](examples/replay.ini) to the pack root as **`shadowRender.ini`**. Use the semantic after each colon, including its numeric index. The declarations above produce this profile if the camera uses a combined matrix.

~~~ini
[Terrain]
version=1
mode=replay
camera=combined
world=TEXCOORD4
uv=TEXCOORD0
light=TEXCOORD1
fog=COLOR2
~~~

**Three mistakes to check before compiling again**

1. `world=TEXCOORD4` identifies a semantic. It doesn’t mean register 4. Use the transformed position your shader projects. Raw chunk-local XYZ makes shadows repeat in each section.
2. Write `fog=COLOR2` for a float4. The renderer reads W itself. If the checker says `fog=none`, **omit the entire fog line**.
3. Check each compiled variant. The requested fields must be distinct floating-point varyings. The compiler can remove unused outputs or pack components differently between stages. A source declaration alone does not guarantee a usable compiled signature.

For a second layout, see [Yildirim 26.60](examples/Yildirim-26.60.ini). It carries position in `COLOR2` and fog in `COLOR3`.

### Depth mode

Choose [depth.ini](examples/depth.ini) when your shader lacks suitable varyings or uses custom logic to discard pixels. The renderer replays the original material from the light’s point of view, then uses scene depth to locate visible surfaces. This preserves custom cutout behavior. Light and fog fading can be limited without recognized terrain fields.

~~~ini
[Terrain]
version=1
mode=depth
camera=combined
~~~

Set `camera` to match your shader. Remove **all** of `world`, `uv`, `light` and `fog` in depth mode. This path still needs a supported camera, a compatible depth target and terrain that writes depth.

## 3. Validate the profile

Run without `--auto` after saving `shadowRender.ini`.

~~~powershell
.\profile_check.exe "$pack"
$LASTEXITCODE
~~~

For the test material from step 1, the complete manual mapping is shown below. Use this only with the matching test layout.

~~~ini
[Terrain]
version=1
mode=replay
camera=combined
world=PACKPOS2
uv=TEXCOORD6
light=LIGHT3
~~~

That profile produces the following result.

~~~text
Detected regular clock b0[10].x
Manual vertex programs 1, pixel programs 1, unmatched 0
Profile validation passed
~~~

Exit code **0** means the manual checker found at least one matching program of each stage and compiled the required replay stages. It cannot tell whether XYZ represents the correct space or whether shadows look right.

| Result | Next step |
|---|---|
| `Missing or invalid profile or RenderChunk material` | Check the [file search order](#discovery-and-priority). Look for an accidental `.ini.txt` extension, duplicate keys or a replay field left in depth mode. |
| `Automatic fallback for …` | That shader ID didn’t match the manual profile. Compare its compiled semantics and buffer size with the working variants. A profile can pass with unmatched programs. |
| Zero matching vertex programs | Check the camera, input count, required varyings and explicit slots. Remove optional clock and jitter keys while diagnosing. |
| Only an instanced variant fails | Compare its matrix layout and clock against the regular program. Each can use different slots. |

Run the same command for every subpack with a replacement material, using its own root as `$pack`. The checker does not validate appearance overrides.

## 4. Verify in Minecraft

Restart Minecraft after changing a material or INI. Enter a world and press **F8**. To see which path the game actually used, run this in PowerShell.

~~~powershell
Select-String -Path "$env:LOCALAPPDATA\DynamicShadows.log" -Pattern 'Manual terrain|Inferred terrain|Resource pack shadow settings|Restored global|Original material replay'
~~~

`Manual terrain profiles` reports what the startup scan found. **`Manual terrain profile selected (replay)`** or **`(depth)`** confirms a draw used it. Automatic messages can appear alongside these because the renderer prepares fallback stages too.

| Test | Expected result | If it fails |
|---|---|---|
| Disable **Lighting → Day cycle** and compare headings 90° and 270° at elevation 35°. | A pillar’s shadow changes sides. | Check camera packing and the selected mode. Check for pack overrides before adjusting F8. |
| Cross a chunk boundary and turn around the pillar. | The shadow stays attached to its base. | Check section transforms, instance offsets and displacement in `world`. |
| Put leaves in front of a sunlit wall. | Gaps in the leaves appear in the shadow. | Check atlas coordinates and alpha sampling. Try depth mode for custom discard logic. |
| Walk from daylight into a torch-lit cave, then look toward fog. | Shadow strength follows the configured fades. | Check block/sky channel order and fog alpha. |
| Restore **Day cycle** and compare morning, evening and night. | Direction follows the pack’s sky. | Compare regular and instanced clock slots. Check whether the pack uses a custom sun path. |

## Pack settings

To change only darkness and distance, copy [the small pack INI](examples/DynamicShadows.ini) beside `manifest.json`. Leave out keys that should stay under player control.

~~~ini
[Shadows]
strength=0.50
shadow_distance=72
~~~

This sets darkness to 0.50 and radius to 72 blocks. **F8 displays and saves the player’s global settings.** A pack can override individual values while active. It cannot turn shadows back on after the player disables them.

### Pack settings reference

| Keys | Accepted values | Effect |
|---|---|---|
| `enabled`, `day_cycle`, `moon_shadows` | 0 or 1 | Enable shadows, follow time, allow moonlight |
| `preset` | Integer 0–3 | [Quality presets](README.md#settings) |
| `shadow_res`, `shadow_distance` | 256–3072 texels, 16–192 blocks | Map size and radius |
| `strength`, `tint_red`, `tint_green`, `tint_blue` | 0–1 | Darkness and color |
| `shadow_softness`, `depth_bias` | 0.25–3, 0.10–3 | Edge width and surface offset |
| `fade_start` | 0.30–0.95 | Fraction of the radius before fading begins |
| `light_fade`, `cave_fade`, `fog_fade` | 0–1 | Fade near block light, under cover and in fog |
| `azimuth`, `elevation`, `sun_tilt` | 0–360°, 10–85°, −60–60° | Heading, fixed height and daily path tilt |

Save as UTF-8, up to 16 KiB. Use lowercase keys, decimal points and one assignment per line. Unknown keys, GUI controls and invalid numbers are ignored. Numeric values clamp to their ranges. Explicit resolution and distance override the preset.

### Subpacks and shared shaders

Settings merge in the order below. The last value for each key wins.

1. `DynamicShadows.ini`
2. `renderer/materials/DynamicShadows.ini`
3. `subpacks/<name>/DynamicShadows.ini`
4. `subpacks/<name>/renderer/materials/DynamicShadows.ini`

For example, a subpack with its own material and only `strength=0.35` under `[Shadows]` inherits the base pack’s 72-block radius.

Dynamic Shadows identifies settings from the active vertex and pixel shader pair. Identical pairs in packs with different settings can be ambiguous. If no other pair identifies the pack, the renderer returns to global values after four unmatched terrain frames. Menus don’t count. Check the log for `Resource pack shadow settings applied` and `Restored global shadow settings`.

## Camera and time

Both modes require Shader Model 5 terrain with a vertex constant buffer at `b0`. The manual matcher treats four inputs as regular terrain and seven or eight as instanced terrain. Slots below count float4 values from the start of the bound buffer range.

| `camera` | Slots 0–3 | Slots 4–7 | Slots 8–11 |
|---|---|---|---|
| `combined` | View-projection | Section model for regular terrain | Shader-specific |
| `split` | Projection | View | Section model for regular terrain |

**Leave clock keys out first.** Detection runs per vertex program. The renderer searches for a named time uniform such as `BUILTIN_MinecraftTimeOfDay` or a recognizable circular time calculation. Animation math can look similar.

If a regular program stores time at byte offset 352, divide by 16 to get slot 22. Set `clock=22` only if `b0[22].x` holds time in turns from noon. Sunset is 0.25, midnight 0.5 and sunrise 0.75. Use `batch_clock` for instanced programs. Omit a key if that type of program uses different slots across variants.

- Clock slots must fit the buffer and be below 4096. Avoid camera and model matrices. A manual clock uses the configured sun path.
- For split cameras only, `jitter=12` reads XY from slot 12 for a projection correction on the depth path. Use the actual slot, below 64 and distinct from clock slots. Omit it unless the shader needs that correction.

## Discovery and priority

The mod scans extracted `resource_packs` and `development_resource_packs` under the game’s `data` directory, `%APPDATA%\Minecraft Bedrock` and its `Users\*\games\com.mojang` folders. It also checks the game’s `data\renderer\materials`.

For a custom launcher or archived pack, put an identical Windows `RenderChunk.material.bin` and the profile together in `mods\DynamicShadows\profiles\MyPack\` under the game directory. The scanner can’t open archives. The material size limit is 64 MiB.

**Profiles use the first existing file.** Unlike appearance settings, profiles do not merge.

1. `renderer/materials/shadowRender.ini`
2. `shadowRender.ini`
3. `renderer/materials/DynamicShadows.material.ini` (legacy)

Use UTF-8 up to 4 KiB, one `[Terrain]` section and one assignment per line. Keys are case-sensitive. Put comments on separate lines starting with `;` or `#`. Unknown or repeated keys invalidate the profile. An invalid higher-priority file sends the renderer back to automatic detection.

A replacement material in a subpack needs its own profile if automatic detection fails. The scanner reads compiled shader IDs at startup. Identical shader IDs in another pack share the mapping. Conflicting profiles disable manual matching for the affected IDs until restart.

[Player setup](README.md) · [Renderer and pack-specific notes](docs/RENDERER.md) · [Build from source](docs/BUILD.md)
