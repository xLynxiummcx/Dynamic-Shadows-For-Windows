# Renderer notes

[Installation and controls](../README.md) · [Terrain profiles](../SHADER-AUTHORS.md)

## Direct3D 12 preview

The game selects the graphics API. Use standard graphics on the default adapter. Open `%LOCALAPPDATA%\DynamicShadows.log` after entering a world.

| Log entry | What it confirms |
|---|---|
| `Observed D3D12 swap chain` | The game presented a D3D12 frame. |
| `D3D12 terrain pipeline matched` | The renderer recognized a terrain pipeline and created its shadow caster. |
| `D3D12 terrain shadow map resolved` | A command list recorded the shadow pass. Check the result visually with fixed light. |
| `D3D12 SunMoon direction captured` | The GPU returned a valid sun or moon direction for use across command lists. |

The match and resolve messages appear once per session. F8 keeps the last confirmed light source for two seconds across extra presents. After that, recent terrain draws without a resolve show **No shadow pass**. With no recent terrain activity, the panel returns to **Waiting for terrain**.

The renderer replays direct indexed and non-indexed draws into a light-space depth map. It reconstructs terrain positions from a separate camera depth buffer and adjusts the expected depth at each shadow texel using the local surface slope. A weighted 3×3 filter expands to 5×5 for softer shadows.

With Day cycle enabled, a recognized terrain clock takes priority. Otherwise, terrain uses a SunMoon draw recorded earlier on the same command list. If the sky draws later or on another list, its direction becomes available when the game recycles the sky command allocator. The renderer falls back to fixed lighting when the last sample is more than eight presents old. Disabling Day cycle always selects fixed lighting.

The viewport can cover part of the target, including an offset region. The color and depth textures must have matching dimensions and sample counts. Each terrain draw also writes to a single-sample camera depth buffer. The final shadow pass tests that depth against the original game depth without writing to it. This adds GPU work and can leave small differences at MSAA edges. The log records the sample count when a pass starts for the first time or changes sample count. Terrain color passes using an EQUAL depth test after a depth prepass can cast shadows. Surfaces facing away from the light retain ambient shading. When the first draw provides a section model matrix, the renderer aligns shadow texels to the section grid to reduce shimmer during camera motion. Instanced draws without a model matrix cannot supply this anchor.

Indirect draws, pipeline streams, RTX and Vibrant Visuals are outside preview coverage. Missing chunks can cause gaps because D3D12 does not reuse earlier geometry. D3D11 fog, cave and torch fades are unavailable.

The remaining sections cover Direct3D 11.

## Startup

A background worker compiles HLSL bytecode. The render thread creates GPU resources at frame boundaries and queues opaque and cutout stages as vertex layouts appear. Draws continue during compilation, so shadows can take a few seconds to appear. Settings take effect when replacement resources are ready. The renderer supports single-threaded D3D11 devices.

## Coverage and limitations

Recognized terrain shader pairs use the custom caster and receiver stages with their existing constant-buffer layouts. On single-sample targets the renderer records visible terrain and shades it once with the current frame's map. This costs about 40 MiB of extra GPU memory at 1080p. Multisampled or unsupported recording targets retain the previous-map path with up to one frame of lag. Section alignment corrects only sub-milliblock rounding errors. If an unfamiliar terrain shader appears alongside a recognized pair, the renderer requests a shared depth pass on the next frame. Some casters may be missing during that transition. The F8 settings apply to both paths.

For unpaired terrain shaders and failed custom stage builds, the D3D11.1 fallback substitutes a light camera and replays the original vertex and pixel shaders into a depth map. It reuses the projection across terrain sections while updating each draw's model and material constants. This preserves the material's own cutout logic. A full-screen pass reconstructs positions from scene depth and applies shadows to the rendered colors. It reads compatible depth buffers directly after unbinding them from depth writes. Other depth buffers use a temporary copy.

Only submitted geometry can cast shadows. Culled chunks can leave gaps. Multisampled depth uses sample zero, so edges can differ from per-sample shading. Torch, cave and fog fading depend on recognized shader outputs. Light direction still depends on a supported shader clock or celestial draw. This build has no direct game clock hook. If the sky and clock are unavailable, try fixed lighting.

Vibrant Visuals, RTX, entity and first-person hand shading, translucent casters, cascades, visible sun repositioning and the Android settings menu are outside this build.

The mod temporarily clears D3D11 camera predication for light-space draws and restores it for the game and visible receivers. The predicated counter in the renderer log counts draws that had a predicate bound. It cannot tell whether the GPU would have skipped them. The mod cannot replay terrain Minecraft never submits.

### Terrain geometry

The renderer captures opaque triangle lists during the normal caster pass. Two 12 MiB GPU buffers hold up to 262,144 triangles each. Live draws get space first. The cache skips indirect draws, batches without an individual section model, cutouts, and geometry that does not fit. The renderer records up to 1,024 section submissions per frame. It skips mesh replay if the list overflows or it cannot safely identify the sections.

For up to 48 terrain frames, the renderer projects missing triangles within 32 blocks using the current light. A fresh section draw replaces the old geometry, even if its vertex buffer was reused. When current terrain positions are available, a visible opaque surface behind the old triangle's center also invalidates it. The renderer discards history after idle timeout, a detected pack settings switch, or excessive measured motion. An unseen edit, a moving opaque surface, or an empty section without visible terrain behind it can still leave a temporary shadow. The renderer has no world edit notifications.

In DynamicShadows.log, reservedVertices counts live vertex reservations. replayPasses counts GPU replay attempts, including passes where all triangles were rejected. Neither measures the number of missing sections.

### Depth fallback

Without mesh replay, the renderer can retain nearby blocker depths in two textures using up to 8 MiB total. Cached ground shadows last for 12 rendered terrain frames and fade out by frame 21. Coverage fades between 16 and 24 blocks, limited by the central 1024 texels of the map. The renderer keeps mesh replay out of this history to prevent stale geometry from extending its own lifetime.

DX11 also records the highest projected surface in each 8×8 group of shadow texels. These summaries use up to 128 KiB across two frames. On level ground, the renderer skips filtering when every group touched by the filter is too low to cast a shadow. A group with a retained blocker always takes the full filter path. Shadow resolution, softness and distance settings are unchanged.

## Pack-specific behavior

NXS 3.0 support uses the Windows SunMoon shader pair from the merged pack. Keep SunMoon.material.bin active alongside RenderChunk.material.bin and enable the day cycle. The mod reconstructs the direction on the GPU using the camera from the same frame as the projected disc. A sky draw after terrain updates shadows on the next frame. Look for "NXS projected SunMoon captured before terrain" or "NXS projected SunMoon captured after terrain" in DynamicShadows.log. A hidden or replaced celestial pass can prevent tracking.

### Newb Classic 16.57 and compatible variants

The renderer detects Newb-style Windows D3D11 terrain from the matrix, UV, light and time calculations at shader creation. It no longer requires a checksum for each Newb release. Newb uses TEXCOORD3 for material data. The mod reads time from vertex constant buffer 0, register 23 or 24 depending on the vertex program. Day cycle uses the pack's tilted sun and moon paths. Leave heading at 90 and path tilt at 0 for the pack defaults. With day cycle disabled the normal fixed direction applies.

Look for "Newb terrain ready (clock 23)" or "Newb terrain ready (clock 24)" in DynamicShadows.log. The F8 clock indicator refers to the terrain clock with this pack. The tested pack options are Default, Rounded Clouds, Realistic Clouds, Box Clouds, Chunk loading animation, No fog effect, No wave effects, and No fog and wave effects. Rounded Clouds inherits the base terrain material. Third-party forks may use different register packing, projection math or sun paths. The detector assumes the Classic sun and moon angles. A matching layout alone cannot establish what values a shader puts in each field.

To test a local copy of the pack, run the following from the source directory after building. Replace the path with the extracted pack root. Each terrain file should report five or six Newb vertex programs with shadows moving from right to left in the two test frames.

~~~powershell
$materials = Get-ChildItem "path/to/newb-classic-16.57-multiplatform" -Recurse -Filter RenderChunk.material.bin
out/Release/material_test.exe $materials.FullName
~~~

### IzH RD and IzH RD Reimagined

The renderer checks the vertex projection to identify camera-relative positions in TEXCOORD4. The original TEXCOORD3 contains raw vertex coordinates. The caster and receiver use the transformed position, including on instanced draws. With Day cycle enabled, the log should show "Using terrain time-of-day register" when the pack supplies the first clock sample. Light direction follows the configured heading and tilt. A pack-specific sun path can differ.

Local WARP testing used Reimagined 2.0 base, expm, full and mixed terrain shaders and the older IzH RD 0.5 layout. It tests offset sections and scaled instances at two times with a white pixel shader. These tests isolate shadow placement and do not reproduce the pack's complete lighting or atmospheric effects.

## Diagnostics and testing

The Direct3D WARP test renders a floor and a raised square, reads back shadow pixels for two sun positions and a moon phase, and checks configuration parsing. It tests the time uniform at nine points including the day wrap. Shadow maps use 24-bit depth. Matching terrain and celestial shader checksums were found locally in 1.26.71.1. Version 2.5 was tested on WARP with alternating section order, offset meshes, and both D24 and D32 scene depth. A custom shader with arbitrary interpolators discards half the caster. The test checks for a shadow under the solid half, light under the hole and unchanged destination alpha with both single-sample and 4× MSAA targets. In-game appearance and performance still need verification.

A fresh log is written on startup at %LOCALAPPDATA%\DynamicShadows.log.

Debugger messages start with [DynamicShadows]. The exported DynamicShadows_Stats function writes four unsigned 32-bit counters to caller-provided storage for shader matches, terrain draws, caster replays and full-screen resolves.

Run `out/Release/material_test.exe path/to/RenderChunk.material.bin` on a local Windows material to count compatible shaders. This checks signatures and compiles matching replay stages on D3D11 WARP. For Newb Classic 16.57 it also renders a synthetic floor and caster through each recognized terrain vertex program with a white test pixel shader at two times of day through both replay paths. It does not test the full material in Minecraft. The WARP test covers all four layouts, including packed opaque blocks with a transparent atlas, extra presentations without terrain, a moving camera and a stepped cliff. Custom replay samples shadows on walls even when the sun is parallel to them. Side and back faces retain ambient fill, while cutouts remain two-sided. At the default softness the filter uses nine contiguous samples. Higher softness uses up to 25 samples.
