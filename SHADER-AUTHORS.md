# Dynamic Shadows 2.11.0 shader author guide

Start with an extracted Windows pack. Run the commands below from the extracted Windows x64 ZIP folder, or use the checker in `out/Release` after building from source. Restart Minecraft after changing materials or INIs.

| Goal | What to ship |
|---|---|
| Try automatic terrain shadows | Your existing Windows RenderChunk material |
| Adjust shadow appearance | [DynamicShadows.ini](examples/DynamicShadows.ini) with only your overrides |
| Correct a terrain layout | Adapt [replay.ini](examples/replay.ini) or [depth.ini](examples/depth.ini) and rename it `shadowRender.ini` |

## Try automatic detection first

For example, Newb x Horizon 15.24 needs no manual profile. Its terrain signature uses WPS0 for world position, TEXCOORD0 for UV, TEXCOORD1 for light, and COLOR2.w for fog. The clock slot is detected automatically.

You can ship a compatible Windows RenderChunk.material.bin with no INI files. To test automatic detection even when a manual profile exists, run

~~~powershell
.\profile_check.exe --auto "C:\MyPack"
~~~

The checker reports inferred fields for newly mapped layouts. Built-in layouts may only show program counts. In game, look for "Inferred terrain" in DynamicShadows.log. A manual profile still wins for matching shaders, including identical shaders in another installed pack.

The loader recognizes combined and split camera matrices in vertex constant buffer b0. For unfamiliar outputs it follows the coordinates used in projection, the atlas and light inputs, and distance-dependent fog alpha. A matching pixel shader must accept the same registers and components. Missing or ambiguous fog is omitted. If the other fields cannot be resolved, camera-compatible terrain can still use scene depth. Custom matrix packing, nonlinear coordinates, and unrelated effects with similar math can defeat detection. Check the rendered result before releasing your pack.

## Set the look of your shadows

Copy [DynamicShadows.ini](examples/DynamicShadows.ini) beside the extracted pack's manifest.json. Your pack needs a Windows renderer/materials/RenderChunk.material.bin. The terrain profile below is optional. Restart Minecraft after edits.

~~~ini
[Shadows]
strength=0.50
shadow_distance=72
~~~

These two lines set darkness and distance in blocks. Other settings come from the player's saved F8 preferences. Use the lowercase shadow keys in the [full INI](DynamicShadows.ini), with one assignment per line. Save as UTF-8 up to 16 KiB. Unsupported keys, invalid numbers and GUI keys are ignored. The player's off switch always wins. A preset sets both resolution and distance, then explicit shadow_res and shadow_distance values take priority.

The mod reads DynamicShadows.ini at the pack root, then in renderer/materials. A subpack with its own RenderChunk inherits these values and can override them in the same two locations under `subpacks/<name>`. Later files win per key.

When terrain draws, both the vertex and pixel shaders must match a scanned material. Identical pairs shared by packs with different settings cannot identify a pack. Ambiguous pairs use global settings when no other pair identifies the pack. Four terrain frames without a match restore global settings. Menus do not count. F8 shows global values and saves only those values. Look for "Resource pack shadow settings applied" in DynamicShadows.log.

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

Numeric controls clamp to their ranges. Invalid switches and presets are ignored. To isolate terrain alignment from clock detection, set `day_cycle=0` and `elevation=35`, then compare `azimuth=90` and `azimuth=270` across restarts.

## Describe your terrain layout

Place shadowRender.ini beside manifest.json and DynamicShadows.ini. Either INI works independently. The loader checks these paths in order and uses the first file it finds. An invalid profile falls back to automatic detection.

1. renderer/materials/shadowRender.ini
2. shadowRender.ini at the pack root
3. renderer/materials/DynamicShadows.material.ini for older packs

Save the profile as plain UTF-8. Use one `[Terrain]` section and one assignment per line. Names are case-sensitive. Unknown or duplicate keys invalidate the profile. Put comments starting with `;` or `#` on separate lines. The mod reads the DXBC IDs from renderer/materials/RenderChunk.material.bin at startup. You do not need to copy hashes into your profile. Restart Minecraft after changing the material or profile.

~~~text
MyPack/
  manifest.json
  DynamicShadows.ini
  shadowRender.ini
  renderer/
    materials/
      RenderChunk.material.bin
~~~

For a subpack with its own RenderChunk, put shadowRender.ini at the subpack root or in its renderer/materials folder. The base profile does not automatically cover a replacement material.

## Choose a mode

Use **replay** when you export camera-relative positions. The example below matches the base IzH RD Reimagined 2.0 layout. Substitute the actual uppercase semantic names and numeric indices from your compiled Windows vertex outputs.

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

| Key | Meaning |
|---|---|
| world | Camera-relative XYZ in a float3 or the first three lanes of a float4, including animated displacement |
| uv | Atlas coordinates in XY. Cutouts use the atlas at t1/s1 |
| light | Torch and sky levels in XY, normalized to 0–1 |
| fog | Optional float4 with fog amount in alpha. Omit if unavailable |

For example, the replay profile above describes these HLSL vertex outputs. Keep the values live through compilation and inspect the compiled signature for each variant.

~~~glsl
//varying.def.sc
    vec3 v_worldPos  : TEXCOORD4;
    vec2 v_texcoord0      : TEXCOORD0;
    vec2 v_texcoord1     : TEXCOORD1;
    vec4 v_fog     : COLOR2;
~~~

The index in `TEXCOORD4` is a semantic index. The compiler chooses the physical register. A different pack can use [COLOR2 for position](examples/Yildirim-26.60.ini) instead.

The fields must be distinct. Replay needs float varyings and matching physical register packing. If you store raw local coordinates in TEXCOORD3 and the transformed position in a different field, set world to that transformed field.

Use **depth** when the vertex outputs lack suitable fields, or your pixel shader has its own cutout logic. This requests the original material replay and full-screen scene-depth path. Omit world, uv, light and fog.

~~~ini
[Terrain]
version=1
mode=depth
camera=combined
~~~

## Camera and optional registers

**Leave clock and batch_clock out by default.** The mod looks for time of day separately in each terrain vertex program, including instanced variants. Run profile_check.exe to see detected slots. Only add an explicit slot if detection fails or picks the wrong value. An explicit slot takes priority for that type of draw.

The loader checks for a named time-of-day uniform such as BUILTIN_MinecraftTimeOfDay. If names are missing, it looks for a value converted from turns to radians and used for a circular path. Animation math can look similar. Shaders that hide the calculation, use another buffer or component, or omit time entirely may need sky lighting or a fixed direction instead. The generic clock reader supports the X component of a float4 slot in vertex buffer b0.

Both modes require a Shader Model 5 Windows D3D11 terrain vertex shader with 4, 7 or 8 inputs and a vertex constant buffer at b0. The mod treats the 7 and 8 input forms as instanced. All register numbers below are zero-based float4 slots relative to the bound b0 range.

| Setting | Layout |
|---|---|
| camera=combined | View-projection in slots 0–3. Non-instanced section model in 4–7 |
| camera=split | Projection in 0–3 and view in 4–7. Non-instanced section model in 8–11 |
| clock=22 | Optional example. Read non-instanced time of day from slot 22, component X |
| batch_clock=6 | Optional example. Read instanced time of day from slot 6, component X |
| jitter=12 | Optional split camera correction for the depth path. XY at slot 12 offsets projection row 2 by +X and −Y. Choose a slot after the matrices |

Use the actual slots for your shader. Divide a byte offset by 16 to get the slot. Clock slots must be below 4096 and jitter below 64. All must fit in the declared buffer, follow the camera matrices and avoid overlapping the model. Jitter cannot share a clock slot. Time is in turns from noon, with sunset at 0.25 and midnight at 0.5. Omit the clock keys when slots vary between programs. The mod can still use an automatically recognized terrain clock, sky or fixed direction. A manual clock uses the configured sun path. Leave the automatic Newb profile in place if you want its special sun and moon angles.

## Discovery and priority

The loader checks extracted resource_packs and development_resource_packs in the game data directory, %APPDATA%\Minecraft Bedrock and its Users\*\games\com.mojang folders. It also checks the game data\renderer\materials directory. For a custom launcher or a zipped pack, place the profile and an identical copy of the Windows material together in a subdirectory such as mods\DynamicShadows\profiles\MyPack under the game directory. The profile reader does not open archives. It scans only profiles up to 4 KiB and materials up to 64 MiB.

For draws with matching vertex and pixel profiles, the declared mode takes priority. The regular detector remains available when a profile is absent, invalid, conflicting, missing a required field, or rejected by replay compilation. A conflicting declaration for the same shader ID disables that ID's manual match for the session. Some draws can be skipped during shader warm-up. The renderer still needs compatible render targets and depth writes. A valid declaration with incorrect coordinate meanings can give wrong shadows.

## Validate before distribution

From PowerShell run the included checker against the pack root or its renderer/materials folder.

~~~powershell
.\profile_check.exe "C:\MyPack"
~~~

In manual mode the checker reports unique matched vertex and pixel programs and unmatched IDs. It compiles opaque and cutout stages for replay profiles. It exits with a nonzero code if the files are invalid, either stage has no matches, or replay compilation fails. Review unmatched programs even if validation passes. A passing check cannot validate coordinate meanings or the final image.

In `%LOCALAPPDATA%\DynamicShadows.log` look for "Manual terrain profiles" at startup, then "Manual terrain profile selected" in a world. Automatic layout messages can also appear because fallback stages are prepared independently. Remove the profile and restart to return to automatic detection.

### Read the results

- **Automatic terrain VS** counts recognized replay vertex programs. **Candidate PS** counts possible pixel programs. A successful automatic check can report only depth fallbacks. It does not guarantee that a particular pair will run.
- **Automatic fallback for** identifies a program outside the manual mapping. Compare its compiled inputs, outputs and buffer length with the mapped variants. Check instanced draws separately.
- **Missing or invalid profile or RenderChunk material** means the checker could not load the manual inputs. Check the directory, file priority, spelling and size limits. Use `--auto` if you have no profile.
- Run the checker separately on each subpack that replaces the material. The checker inspects terrain only. Check pack settings in game.

### In-world checklist

1. Start with fixed lighting. Walk across chunk boundaries and compare a raised block's shadow from two camera angles. Sliding or repeating shadows suggest incorrect world coordinates or camera packing.
2. Check leaves against a wall. A solid rectangle suggests a UV or alpha-test mismatch. Try depth mode for custom discard logic.
3. Compare open sky, a torch-lit cave and distant fog. Check the order of the light channels and the meaning of fog alpha.
4. Enable the day cycle. Check both sides of noon and a night scene. If time jumps as sections change, compare regular and instanced clock slots.
5. Switch back to stock terrain and verify global settings return. Check the log for conflicting profiles if other installed packs share bytecode.
