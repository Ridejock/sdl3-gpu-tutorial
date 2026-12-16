**Previously:** [Part 2: drawing text](part-02-text.md). The series code is in [this repository](https://github.com/Ridejock/sdl3-gpu-tutorial).

# Part 3: palettes

A palette image, also called an indexed-color image, is two small pieces of data. The picture is a grid of index numbers, one per pixel: "use color 0", "use color 3", and so on. The palette is the color table those numbers point at. The color lives only in the table.

You have already drawn two of these. The Part 1 checkerboard is a 2-color palette: each cell is the light index or the dark index. A 1-bit glyph from Part 2 is the same thing: a filled square is index 1 (ink), and an empty square is index 0 (transparent).

![Part 3 on Lavapipe: one ship in the blue, red, and green palettes, and a fourth ship fading to night](images/part-03-palettes-lavapipe.png)

The finished program is [`parts/03-palettes/main.cpp`](../parts/03-palettes/main.cpp). The shaders are in [`parts/03-palettes/shaders/`](../parts/03-palettes/shaders). The steps below are how to grow that program. Each step adds one small piece. The snippets highlight the key lines of that step, not the whole file. Type it in, build, and check the checkpoint before you continue. If you are reading the finished file instead of typing, the same checkpoints tell you what that piece is doing. A few early snippets are temporary and a later step replaces them. Those are marked.

Press **F** in the finished program to turn the green ship into a white hit flash. `GUIDE_FRAMES=120 ./out/debug/palettes` quits after 120 frames.

## Before you start: when does the CPU wait for the GPU?

The short answer is yes, they have to sync. The longer answer is: not every frame, and not after every draw.

The CPU and the GPU run at the same time. You record work into a command buffer with `SDL_AcquireGPUCommandBuffer`, then `SDL_SubmitGPUCommandBuffer` hands that list to the GPU and returns at once. The GPU may still be drawing last frame while you are already recording the next one. That overlap is called **frames in flight**. SDL's default is two. You can change it with `SDL_SetGPUAllowedFramesInFlight(device, n)`, where `n` is 1, 2, or 3. Higher values hide GPU bubbles and add a little visual latency. Lower values do the opposite. Calling that function stalls and flushes the queue, so set it once after you create the device, not in the loop. The samples leave the default alone.

You only wait when you have to. Part 2's [`main.cpp`](../parts/02-text/main.cpp) already has three of the four places below: the waiting swapchain acquire, `cycle = true` on the vertex upload, and `SDL_WaitForGPUIdle` at shutdown. The fourth, reading data back, is a fence example to keep for later.

### 1. Acquiring the swapchain

This is the only wait a normal frame ever sees. Part 2's frame loop ([`parts/02-text/main.cpp`](../parts/02-text/main.cpp#L501)) calls `SDL_WaitAndAcquireGPUSwapchainTexture`. If the CPU has already submitted the allowed number of frames and the GPU has not finished the oldest one, this call blocks until a swapchain texture is free. Then it gives you that texture. Submitting the command buffer also presents it. There is no separate swap-buffers call.

`SDL_AcquireGPUSwapchainTexture` has the same arguments, but it does not wait for a free image. If too many frames are in flight, it returns `true` and fills the texture pointer with `NULL`. That is not an error; it means "try again later." In the default VSYNC present mode it may also wait for vblank. The wiki recommends `SDL_WaitAndAcquireGPUSwapchainTexture` unless you are doing your own timing, because the non-waiting call can let command buffers pile up and grow memory. This series uses the waiting call.

A `NULL` texture can also appear when the window is minimized or hidden. Skip drawing, but still submit the command buffer. Do not call `SDL_CancelGPUCommandBuffer` after a swapchain texture was acquired. Part 3's loop uses the same waiting call, so it follows the same rules.

### 2. Reading data back

Uploads go CPU to GPU. A screenshot or a GPU pick goes the other way: you create a transfer buffer with `SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD`, record `SDL_DownloadFromGPUBuffer` or `SDL_DownloadFromGPUTexture` in a copy pass, and submit with a fence. The copy is not finished until that fence signals. Wait only when you actually need the bytes. You can keep recording frames and poll with `SDL_QueryGPUFence` if you can tolerate a frame or two of latency.

```cpp
SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);

SDL_GPUFence* const fences[] = { fence };
SDL_WaitForGPUFences(device, true, fences, 1);

void* data = SDL_MapGPUTransferBuffer(device, download, false);
// read the bytes...
SDL_UnmapGPUTransferBuffer(device, download);
SDL_ReleaseGPUFence(device, fence);
```

`true` in `SDL_WaitForGPUFences` means wait for every fence in the array. Map with `cycle = false` here: the GPU is done with the transfer buffer, so you want those exact bytes. Release the fence when you are finished, or it leaks. Neither Part 2 nor Part 3 reads data back. The pattern is here so you do not stall the whole device with `SDL_WaitForGPUIdle` just to grab a screenshot.

The swapchain texture is write-only, so download from your own buffer or offscreen texture, not from the swapchain itself.

### 3. Rewriting data every frame: `cycle`

Submit does not wait, so last frame's draw may still be reading a vertex buffer while this frame wants to fill it again. Every SDL GPU call that writes a resource takes a `cycle` flag. With `cycle = true`, if that resource is still bound to a submitted command buffer, SDL rotates to a fresh internal copy instead of overwriting data in flight. The handle you hold stays the same.

Part 2 already does this for the live text ([`parts/02-text/main.cpp`](../parts/02-text/main.cpp#L509-L522)). The snippet is trimmed: it leaves out the `if (mapped)` check and the `source` and `destination` setup.

```cpp
void* mapped = SDL_MapGPUTransferBuffer(device, transfer, true);
std::memcpy(mapped, vertices.data(), byteCount);
SDL_UnmapGPUTransferBuffer(device, transfer);

SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
SDL_UploadToGPUBuffer(copy, &source, &destination, true);
SDL_EndGPUCopyPass(copy);
```

Both flags are `true`: one for the transfer buffer you map, one for the GPU vertex buffer you upload into. Unmap before you record the copy. One-shot uploads, like the font atlas or the checkerboard, use `cycle = false` because nothing in flight is reading them.

`SDL_UploadToGPUTexture` has the same flag. Part 3 uses it in step 6: the palette texture is rewritten every frame for the day/night fade, so that upload and its transfer buffer use `cycle = true` too. `SDL_GPUColorTargetInfo` has a `cycle` field too, which matters when you redraw an offscreen texture every frame. You can leave it `false` for the swapchain; each acquire already gives you a new image. `SDL_GPUTextureTransferInfo` has no `cycle` field; the flag lives on the upload call. After a cycle, the new copy's contents are undefined until you write them again, so rewrite everything you will read.

### 4. Shutdown

Before you release buffers, textures, pipelines, or the device, call `SDL_WaitForGPUIdle`. That blocks until the GPU has finished every outstanding command. Part 2 does this at the end of `main` ([`parts/02-text/main.cpp`](../parts/02-text/main.cpp#L551)), and on its early-exit paths. Part 3 does the same at the end of `main`. It is the right tool for teardown, not for the frame loop.

### What not to do

- Do not call `SDL_WaitForGPUIdle` every frame. That forces the CPU to sit idle until the GPU has finished the frame you just submitted, and you lose the overlap that frames in flight are for.
- Do not wait on a readback fence in the same frame unless you need those bytes immediately. If you can wait a frame, the GPU stays busy.
- Do not map a per-frame transfer buffer with `cycle = false`. You will tear or flicker as you overwrite data the GPU is still reading.
- Do not cancel a command buffer after a swapchain texture was acquired.

For a normal frame in this series, the story is simple: record, `SDL_WaitAndAcquireGPUSwapchainTexture`, cycle the dynamic upload, submit, and only wait for idle when the program quits.

---

## Why palettes are still useful

Courses skip palettes now that photos are stored as RGBA. They are still useful while you build a game:

- **Variants and teams.** One ship picture, three palettes. The red and green enemies are the same pixels with another table.
- **Hit flashes.** For a few frames, use a palette whose entries are white. Then go back to the normal table.
- **Recolor in one edit.** Change three entries and the whole sprite follows. You do not repaint every pixel.
- **Day, night, mood.** Blend the table toward a night table, and every sprite that shares it follows.
- **Tiny memory.** The picture is indexes. The colors are a handful of bytes. In this part the 16×16 ship is 256 bytes of indexes, and one palette is 32 bytes. The same ship stored as RGBA is 1024 bytes, and every extra color scheme is another 1024.
- **Programmer art.** Invent the table in code and paint indexes with characters. No image file, and the placeholder is easy to throw away later.

Keep the palette as data, a `constexpr` array of colors. Drawing code names an index. It does not paste `66, 104, 196` into three different functions. Edit the table, and every picture that uses it changes with it.

## What you are making

Four copies of one 16×16 ship, all drawn from the same index texture:

| Ship | Palette |
| --- | --- |
| 1 | Blue |
| 2 | Red |
| 3 | Green, or white while the flash is on (**F**) |
| 4 | Blue fading to night and back, every 3 seconds |

There are two ways to get the palette onto the screen, and this part builds both:

1. **Expand on the CPU (simplest).** At load time, walk the index grid and write RGBA pixels. Upload that texture the same way as the checkerboard. A new color scheme means expand again and upload again.
2. **Look up in the shader (live swaps).** Upload the indexes as an R8 texture, one byte per pixel, and the palettes as a second tiny texture, one texel per color and one row per palette. The fragment shader reads the index, then reads the palette at that index. Swap schemes by telling the draw which row to use. The sprite pixels stay where they are.

A third option is a **palette uniform**: push the 8 colors as a `float4` array in a fragment uniform buffer instead of a texture. For 8 colors that is fine. A texture is used here because one small texture holds every palette as a row, and changing a palette is just rewriting a few texels.

All of these use **nearest** sampling. A linear filter blends neighboring indexes or neighboring palette entries into colors that were never in the table.

Build from the repo root:

```sh
cmake --preset debug
cmake --build --preset debug --target palettes
./out/debug/palettes
```

Visual Studio writes `out\debug\Debug\palettes.exe`.

---

## 1. Open a window and clear it

**Where:** `parts/03-palettes/main.cpp`, the whole file for now. **CMake:** add a `palettes` target at the end of `CMakeLists.txt`, next to the `text` target from Part 2:

```cmake
# Part 3. Palettes: an index texture plus a palette texture.
add_executable(palettes parts/03-palettes/main.cpp)
target_link_libraries(palettes PRIVATE SDL3::SDL3)
sdl3_gpu_apply_warnings(palettes)
sdl3_gpu_shaders(palettes "${CMAKE_SOURCE_DIR}/parts/03-palettes/shaders"
    Palette.vert vertex Palette.frag fragment Color.frag fragment)
```

The shader step compiles the HLSL with shadercross when it is installed, and otherwise copies the precompiled SPIR-V, DXIL, and MSL from `parts/03-palettes/shaders/`.

Start from Part 1 Checkpoint A ([`parts/01-clear/main.cpp`](../parts/01-clear/main.cpp)) and change the window title:

```cpp
SDL_Window* window = SDL_CreateWindow("SDL3 GPU palettes", 960, 540, SDL_WINDOW_RESIZABLE);
```

The rest is the same: create the GPU device, claim the window, and in the loop acquire a command buffer and the swapchain, clear to the same dark color (`0.08, 0.09, 0.12`), and submit.

**Build and run: you should see** a dark empty window, and the log line `GPU driver: vulkan` (or `direct3d12`, or `metal`).

**If it doesn't work:** a missing driver usually means the shader-format flags or the GPU device came back null. Print `SDL_GetError()`. On Linux, configure needs the X11 and Vulkan packages listed in the Part 1 appendix.

## 2. Draw the ship as index rows

**Where:** above `main`, the sprite data and `MakeIndexGrid`.

This is programmer art. Each row of the ship is a string, and each character is a palette index. `.` is 0, which will be transparent.

```cpp
// '.' is 0 (transparent), '1' outline, '2' hull, '3' hull shade,
// '4' canopy, '5' body panel, '6' engine flame.
constexpr std::array<std::string_view, kSpriteSize> kShip{{
    "................",
    ".......11.......",
    "......1441......",
    "......1441......",
    ".....124421.....",
    ".....124421.....",
    "....12255221....",
    "..111255552111..",
    ".12222555522221.",
    "1223225445523221",
    "1223222222223221",
    ".112322222223211",
    "...1322..2231...",
    "....166..661....",
    ".....66..66.....",
    "................",
}};
```

Read the strings top to bottom and you can see the ship: a nose at the top, two wings, and two engine flames at the bottom. Change a character and you change one pixel. `kSpriteSize` is 16.

Turn the characters into one byte per pixel:

```cpp
std::array<Uint8, kSpriteSize * kSpriteSize> MakeIndexGrid()
{
    std::array<Uint8, kSpriteSize * kSpriteSize> indexes{};
    for (int y = 0; y < kSpriteSize; ++y)
        for (int x = 0; x < kSpriteSize; ++x) {
            const char c = kShip[y][x];
            indexes[y * kSpriteSize + x] = (c == '.') ? 0 : static_cast<Uint8>(c - '0');
        }
    return indexes;
}
```

`'3' - '0'` is 3. Call `MakeIndexGrid` after the device exists, then log each row of `kShip` so you can check the art in the terminal.

**Build and run: you should see** the dark window, and in the log the 16 rows of the ship, exactly as written above.

**If it doesn't work:** a row that is not 16 characters wide makes the picture lean. Count the characters in each string. If the log shows nothing, the loop that logs `kShip` is missing.

## 3. Add the palette tables

**Where:** next to `kShip`.

```cpp
struct Color {
    Uint8 R, G, B, A;
};

constexpr int kColorCount = 8; // palette entries, index 0 is transparent
using Palette = std::array<Color, kColorCount>;

constexpr Color kClear{0, 0, 0, 0};

// Row order in the palette texture. The last row is rebuilt every frame (day/night).
enum PaletteRow { kBlue, kRed, kGreen, kFlash, kNight, kDayNight, kPaletteRows };

constexpr std::array<Palette, 5> kPalettes{{
    // Blue
    {{kClear, {26, 22, 44, 255}, {66, 104, 196, 255}, {40, 62, 128, 255},
      {140, 200, 245, 255}, {250, 214, 110, 255}, {255, 136, 48, 255}, kClear}},
    // Red
    {{kClear, {44, 18, 26, 255}, {204, 62, 62, 255}, {132, 34, 40, 255},
      {250, 160, 140, 255}, {236, 236, 244, 255}, {120, 210, 255, 255}, kClear}},
    // Green
    {{kClear, {18, 36, 26, 255}, {72, 172, 92, 255}, {40, 108, 60, 255},
      {176, 236, 170, 255}, {246, 226, 150, 255}, {255, 190, 70, 255}, kClear}},
    // Flash: every visible index is white.
    {{kClear, {255, 255, 255, 255}, {255, 255, 255, 255}, {255, 255, 255, 255},
      {255, 255, 255, 255}, {255, 255, 255, 255}, {255, 255, 255, 255}, kClear}},
    // Night: the blue palette, darker and bluer.
    {{kClear, {10, 10, 24, 255}, {28, 38, 92, 255}, {16, 22, 58, 255},
      {70, 96, 160, 255}, {110, 106, 120, 255}, {120, 70, 60, 255}, kClear}},
}};
```

Each palette has 8 entries, one per index. Entry 0 is transparent in every palette, so the background around the ship stays the clear color. The ship only uses indexes 1 to 6, so entry 7 is unused and left transparent. Eight keeps the row a power of two, which is a tidy size for a texture.

The `PaletteRow` enum names the rows of the palette texture you will upload in step 6. `kDayNight` is the extra row that step 10 rewrites every frame. `kPaletteRows` is 6, because it is the last name in the enum.

Also log the sizes:

```cpp
SDL_Log("Index grid: %zu bytes. One palette: %zu bytes. One RGBA copy: %d bytes.",
        sizeof(indexes), sizeof(Palette), kSpriteSize * kSpriteSize * 4);
```

**Build and run: you should see** the same dark window, and the log line `Index grid: 256 bytes. One palette: 32 bytes. One RGBA copy: 1024 bytes.`

**If it doesn't work:** if the palette size is not 32, `Color` has padding. Four `Uint8` fields are 4 bytes. If a compiler complains about `std::string_view`, include `<string_view>`.

## 4. Expand on the CPU and draw the blue ship

*Temporary: step 7 replaces the shader and the texture with the palette lookup. This function is only for steps 4 and 5. The finished `main.cpp` does not keep it.*

**Where:** add `ExpandToRGBA` above `main`. Add [`Color.frag.hlsl`](../parts/03-palettes/shaders/Color.frag.hlsl) and [`Palette.vert.hlsl`](../parts/03-palettes/shaders/Palette.vert.hlsl) to `parts/03-palettes/shaders/`, and list them in the CMake shader step.

The simple path looks up every index on the CPU:

```cpp
std::array<Color, kSpriteSize * kSpriteSize> ExpandToRGBA(std::span<const Uint8> indexes,
                                                         const Palette& palette)
{
    std::array<Color, kSpriteSize * kSpriteSize> rgba{};
    for (size_t i = 0; i < indexes.size(); ++i)
        rgba[i] = palette[indexes[i]];
    return rgba;
}
```

Upload the result as an RGBA8 texture, the same transfer buffer and copy pass as the Part 1 checkerboard, with `SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM`:

```cpp
const auto rgba = ExpandToRGBA(indexes, kPalettes[kBlue]);
SDL_GPUTexture* shipTexture =
    CreateSampledTexture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, kSpriteSize, kSpriteSize);
Upload(device, nullptr, shipTexture,
       std::span<const Uint8>(reinterpret_cast<const Uint8*>(rgba.data()), sizeof(rgba)),
       kSpriteSize, kSpriteSize);
```

`CreateSampledTexture` and `Upload` are small helpers in the finished file. They do what Part 1's `CreateTextureRGBA8` does, split in two so the same upload can fill a buffer or a texture.

The vertex shader is the Part 2 text vertex shader: pixel positions, origin top-left, y down, become clip space. The fragment shader for this step just returns the texel:

```hlsl
return Colors.Sample(ColorSampler, texCoord);
```

Turn on alpha blending on the pipeline, as in Part 2 step 6, so the transparent index 0 drops out.

Draw one quad in the middle of the window, 6 vertices, like a Part 2 glyph. Each sprite pixel is a 10×10 block on screen (`kScale` is 10), so the quad is 160×160 pixels. Use a nearest sampler.

**Build and run: you should see** one blue ship in the middle of the dark window, with crisp 10×10 blocks and no rectangle around it.

**If it doesn't work:** a solid rectangle around the ship means blending is off, or entry 0 of the palette is not transparent. A ship with scrambled colors means the upload's `pixels_per_row` is not 16. Colors that look smeared mean the sampler is linear.

## 5. A second color scheme

*Temporary, same as step 4.*

**Where:** the texture setup and the draw loop.

Expand the same indexes with the red palette into a second RGBA texture. Add a second quad to the right of the first, and draw each quad with its own texture:

```cpp
for (int i = 0; i < kShips; ++i) {
    const SDL_GPUTextureSamplerBinding texture{shipTextures[i], sampler};
    SDL_BindGPUFragmentSamplers(pass, 0, &texture, 1);
    SDL_DrawGPUPrimitives(pass, 6, 1, static_cast<Uint32>(i * 6), 0);
}
```

`kShips` is 2 for this step. Both quads are in one vertex buffer. `i * 6` picks the six vertices of ship `i`.

This works, and for a few variants it is fine. But each color scheme is a full 1024-byte RGBA texture, and a change to the art means expanding every scheme again.

**Build and run: you should see** two ships side by side: blue on the left, red on the right. Same shape, different colors.

**If it doesn't work:** two blue ships means both draws bind `shipTextures[0]`. Two ships on top of each other means both quads use the same `x`.

## 6. Upload the index texture and the palette texture

**Where:** the texture setup in `main`. From here on, the CPU expansion is no longer used for drawing.

The index texture is one byte per pixel, `SDL_GPU_TEXTUREFORMAT_R8_UNORM`, like the Part 2 atlas:

```cpp
SDL_GPUTexture* indexTexture =
    CreateSampledTexture(device, SDL_GPU_TEXTUREFORMAT_R8_UNORM, kSpriteSize, kSpriteSize);
Upload(device, nullptr, indexTexture, indexes, kSpriteSize, kSpriteSize);
```

The palette texture is RGBA8, `kColorCount` (8) texels wide and `kPaletteRows` (6) rows tall. One texel is one color. One row is one palette.

```
palette texture, 8 x 6 texels

          index:  0      1        2     3      4       5       6       7
row 0 blue        clear  outline  hull  shade  canopy  panel   flame   clear
row 1 red         clear  outline  hull  shade  canopy  panel   flame   clear
row 2 green       clear  outline  hull  shade  canopy  panel   flame   clear
row 3 flash       clear  white    white white  white   white   white   clear
row 4 night       clear  ...night colors...
row 5 day/night   rewritten every frame: blue blended toward night
```

```cpp
SDL_GPUTexture* paletteTexture = CreateSampledTexture(
    device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, kColorCount, kPaletteRows);
```

Because this texture is rewritten every frame in step 10, create one transfer buffer for it once, and copy from it in the frame loop:

```cpp
void* mapped = SDL_MapGPUTransferBuffer(device, paletteTransfer, true);
if (mapped) {
    SDL_memcpy(mapped, rows.data(), sizeof(rows));
    SDL_UnmapGPUTransferBuffer(device, paletteTransfer);
}
```

Then, after the command buffer is acquired and before the render pass:

```cpp
SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
// paletteSource: paletteTransfer, pixels_per_row = kColorCount, rows_per_layer = kPaletteRows
// paletteDestination: paletteTexture, w = kColorCount, h = kPaletteRows, d = 1
SDL_UploadToGPUTexture(copy, &paletteSource, &paletteDestination, true);
SDL_EndGPUCopyPass(copy);
```

Fill `rows` with the five fixed palettes, and copy the blue palette into the last row for now. Both `cycle` flags are `true`: the GPU may still be reading last frame's palette, so SDL hands you a fresh copy instead of overwriting data in flight.

Nothing samples these textures yet. Take out the step 5 draws of the expanded RGBA textures, so the window goes back to the plain clear until step 7.

**Build and run: you should see** the dark empty window, with no errors in the log.

**If it doesn't work:** `Upload failed` or a validation message about the copy usually means the transfer buffer is smaller than `sizeof(rows)`, or `pixels_per_row` does not match the texture width.

## 7. Look up the palette in the shader

**Where:** [`Palette.frag.hlsl`](../parts/03-palettes/shaders/Palette.frag.hlsl). Load it instead of `Color.frag`, with 2 samplers and 1 uniform buffer.

```hlsl
Texture2D<float4> Indexes : register(t0, space2);
SamplerState IndexSampler : register(s0, space2);
Texture2D<float4> Palette : register(t1, space2);
SamplerState PaletteSampler : register(s1, space2);

cbuffer PaletteChoice : register(b0, space3)
{
    float PaletteRow; // which row of the palette texture this draw uses
    float Pad0;       // three floats, not a float3: a float3 would start at offset 4
    float Pad1;
    float Pad2;
};

float4 main(float2 texCoord : TEXCOORD0) : SV_Target0
{
    // An R8_UNORM texel holding the byte n reads back as n / 255.
    float index = round(Indexes.Sample(IndexSampler, texCoord).r * 255.0);

    uint width, height;
    Palette.GetDimensions(width, height);
    float2 uv = float2((index + 0.5) / width, (PaletteRow + 0.5) / height);
    return Palette.Sample(PaletteSampler, uv);
}
```

Three things to notice:

- **Registers.** Fragment textures and samplers are in `space2`, and the fragment uniform buffer is in `space3`. That is the SDL GPU rule from Part 1.
- **The index.** An R8_UNORM texel that stores the byte 3 reads back as `3 / 255`. Multiplying by 255 and rounding gives 3 again.
- **The lookup.** `(index + 0.5) / width` lands in the middle of texel `index`. `(PaletteRow + 0.5) / height` lands in the middle of the chosen row. `GetDimensions` asks the texture for its size, so the shader does not hard-code 8 and 6.

Bind both textures, in slot order, and tell the draw which row to use:

```cpp
const std::array<SDL_GPUTextureSamplerBinding, 2> textures{{
    {indexTexture, sampler},
    {paletteTexture, sampler},
}};
SDL_BindGPUFragmentSamplers(pass, 0, textures.data(), static_cast<Uint32>(textures.size()));

const PaletteUniforms choice{static_cast<float>(kBlue), 0, 0, 0};
SDL_PushGPUFragmentUniformData(cmd, 0, &choice, sizeof(choice));
SDL_DrawGPUPrimitives(pass, 6, 1, 0, 0);
```

`PaletteUniforms` is four floats, so it is 16 bytes and follows the uniform layout rules. The padding is three `float`s, not a `float3`: a `float3` has to start on a 16-byte boundary, and after `PaletteRow` it would start at offset 4. Draw one ship (`kShips` is 1).

**Build and run: you should see** the same blue ship as step 4, in the middle. It looks the same, but the colors now come from the palette texture.

**If it doesn't work:** a pipeline that fails to create, or a black ship, is often a resource count mismatch: the fragment shader description must say 2 samplers and 1 uniform buffer. A ship with the wrong colors, such as neighboring indexes blended together, means the sampler is linear or the `+ 0.5` is missing. If the log says `No usable shader variant`, the compiled `Palette.frag.spv` (or `.dxil` / `.msl`) is not in `shaders/` next to the executable.

## 8. Palette swaps: more ships, different rows

**Where:** the vertex setup and the draw loop.

Set `kShips` to 3 and add two more quads to the right. Before each draw, push the row that ship should use:

```cpp
const std::array<int, kShips> shipRows{{kBlue, kRed, kGreen}};

for (int i = 0; i < kShips; ++i) {
    const PaletteUniforms choice{static_cast<float>(shipRows[i]), 0, 0, 0};
    SDL_PushGPUFragmentUniformData(cmd, 0, &choice, sizeof(choice));
    SDL_DrawGPUPrimitives(pass, 6, 1, static_cast<Uint32>(i * 6), 0);
}
```

There is still one index texture. The sprite pixels are uploaded once. Only the row number changes from draw to draw. That is the palette swap.

**Build and run: you should see** three ships: blue, red, green. Same shape.

**If it doesn't work:** three ships in the same colors means the row uniform is pushed once before the loop, or the shader reads the wrong register. If the ships are bunched to the left, the centering uses the old `kShips`.

## 9. Hit flash with F

**Where:** the frame loop, input and `shipRows`.

Edge-detect **F**, the same way Part 2 edge-detects **T**, and pick the flash row for the third ship:

```cpp
const bool fDown = SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_F];
if (fDown && !fWasDown)
    flash = !flash;
fWasDown = fDown;

const std::array<int, kShips> shipRows{{kBlue, kRed, flash ? kFlash : kGreen, kDayNight}};
```

Set `kShips` to 4 here. The fourth ship is added now and gets its day/night row in step 10. Until then it shows the blue palette, because step 6 copied blue into the last row.

The flash palette has white in every visible entry, and transparent in entry 0. So the silhouette turns white, and the background does not. Nothing in the index texture changes.

In a game you would turn the flash on for a few frames when a ship is hit, then turn it off. A toggle is enough to see it here.

**Build and run: you should see** four ships: blue, red, green, blue. Press **F**. The third ship turns solid white. Press **F** again and it is green again.

**If it doesn't work:** if F does nothing, the key is read without remembering the previous frame, so it toggles every frame and looks stuck. Keep `fWasDown`. If the whole quad turns white, including the corners, entry 0 of the flash palette is not transparent.

## 10. Day and night

**Where:** the frame loop, the rows you copy into the palette texture.

Make a number that goes from 0 (day) to 1 (night) and back, once every `kDayNightSeconds` (3) seconds:

```cpp
const float seconds = static_cast<float>(SDL_GetTicksNS() - startTicks) / 1.0e9f;
const float night = 0.5f - 0.5f * std::cos(seconds * 2.0f * SDL_PI_F / kDayNightSeconds);
```

Blend each entry of the blue palette toward the night palette, and put the result in the last row:

```cpp
for (int i = 0; i < kColorCount; ++i)
    rows[kDayNight][i] = Mix(kPalettes[kBlue][i], kPalettes[kNight][i], night);
```

`Mix` blends each of the four bytes. Only 8 colors are blended, and only 6 rows × 8 colors × 4 bytes = 192 bytes are uploaded per frame. The 256-byte index texture is never touched.

The fourth ship already uses `kDayNight` from step 9.

**Build and run: you should see** the fourth ship slowly darken to a deep blue night, then brighten back to day, about every 3 seconds. The other ships do not change.

**If it doesn't work:** a fourth ship that never changes means the last row is not the one being rewritten, or the fourth ship uses `kBlue` instead of `kDayNight`. A flicker between frames can mean `cycle` is `false` on a transfer buffer or texture you rewrite every frame.

---

## Where palettes fit in this series

The sprite here is programmer art: typed characters, no image file. That is the plan for later parts too. When the game needs a real sprite, you can replace `kShip` and the palette tables and keep the same two textures and the same shader.

Part 4 starts building Asteroids: a vector ship drawn as a line list.

## What you can check against

The finished files:

- [`parts/03-palettes/main.cpp`](../parts/03-palettes/main.cpp) is the program at the end of step 10.
- [`parts/03-palettes/shaders/Palette.vert.hlsl`](../parts/03-palettes/shaders/Palette.vert.hlsl) and [`Palette.frag.hlsl`](../parts/03-palettes/shaders/Palette.frag.hlsl) are the shaders for the palette lookup. [`Color.frag.hlsl`](../parts/03-palettes/shaders/Color.frag.hlsl) is the plain RGBA shader from steps 4 and 5. SPIR-V, DXIL, and MSL sit beside them.

Parts 1 and 2 are unchanged. `cmake --build --preset debug` also builds `clear`, `quad`, and `text`.
