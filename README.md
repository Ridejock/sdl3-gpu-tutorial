# SDL3 GPU for Beginners

A small C++20 tutorial: open a window, create an SDL GPU device, and draw a spinning textured quad. The same code runs on Vulkan, Direct3D 12, and Metal. SDL3 core only. No engine, no SDL_mixer, no image library.

![The finished sample: a spinning 8x8 checkerboard quad](docs/images/screenshot-lavapipe.png)

**New here?** Clone this repository, build it, and run the spinning quad. The [guide](docs/guide.md) walks through that program. After Section 2, `clear` is a smaller checkpoint that only opens a window and clears it. Building the project from scratch with an AI assistant is optional. Those prompts and a 2-minute checklist are in [Appendix B of the guide](docs/guide.md#appendix-b-from-scratch-with-an-ai-assistant).

## Build and run

You need CMake 3.24 or newer, a C++20 compiler, and a GPU (Lavapipe is enough on Linux). The first configure downloads and builds [SDL 3.4.22](https://github.com/libsdl-org/SDL/releases/tag/release-3.4.22) and checks its SHA256. That can take a few minutes. Later rebuilds are quick. Nothing else is fetched.

```sh
git clone https://github.com/Ridejock/sdl3-gpu-tutorial.git
cd sdl3-gpu-tutorial
cmake --preset debug
cmake --build --preset debug
./out/debug/quad
```

On Visual Studio, use the "x64 Native Tools Command Prompt for VS 2022" and run `out\debug\Debug\quad.exe`. The `debug` preset name is the one in `CMakePresets.json`.

The default build produces four programs:

| Program | What it is | Ninja or Makefiles | Visual Studio |
| --- | --- | --- | --- |
| `clear` | Part 1 Checkpoint A: a window cleared to dark blue, no shaders | `./out/debug/clear` | `out\debug\Debug\clear.exe` |
| `quad` | Part 1: the spinning checkerboard | `./out/debug/quad` | `out\debug\Debug\quad.exe` |
| `text` | Part 2: a title and a live frame-time line | `./out/debug/text` | `out\debug\Debug\text.exe` |
| `palettes` | Part 3: four copies of one ship, in different palettes | `./out/debug/palettes` | `out\debug\Debug\palettes.exe` |

Release uses the `release` preset and `out/release` (Visual Studio: `out\release\Release\`).

```sh
GUIDE_FRAMES=120 ./out/debug/clear  # quit after 120 frames
GUIDE_FRAMES=120 ./out/debug/quad
GUIDE_FRAMES=120 ./out/debug/text
GUIDE_FRAMES=120 ./out/debug/palettes
```

The log line `GPU driver: vulkan` (or `direct3d12`, or `metal`) means SDL picked a backend. `clear` is a dark empty window. `quad` shows the spinning checkerboard. `text` shows a title and a live frame-time line. Press **T** to switch between the font atlas and the hand-drawn bitmap font. The walkthrough is [Part 2: text](docs/part-02-text.md). `palettes` shows four copies of one ship. Press **F** to turn the green ship white. The fourth ship fades from day to night and back. The walkthrough is [Part 3: palettes](docs/part-03-palettes.md).

`cmake --build --preset debug --target clear` builds only the checkpoint.

Already have SDL3 installed? Configure with `-DUSE_SYSTEM_SDL3=ON`.

Linux needs the usual X11/Wayland and Vulkan headers before SDL will configure. The [guide's appendix](docs/guide.md#appendix-a-under-the-hood-diy-build-setup) lists them, including `libxtst-dev` on Debian.

## Shaders

`shaders/`, `parts/02-text/shaders/`, and `parts/03-palettes/shaders/` hold the HLSL source and precompiled SPIR-V, DXIL, and MSL, so Windows and macOS can run without extra tools. If `shadercross` from [SDL_shadercross](https://github.com/libsdl-org/SDL_shadercross) is on your `PATH`, the build recompiles the HLSL (that is the `COMPILE_SHADERS` option, on by default). Pass `-DCOMPILE_SHADERS=OFF` to always use the committed bytecode.

## What's next

Part 1 is this quad. [Part 2](docs/part-02-text.md) draws text: a glyph is just that quad, it is satisfying to see your own words early, and score, lives, and a debug overlay all reuse it. [Part 3](docs/part-03-palettes.md) is palettes. The checkerboard and a 1-bit glyph are already indexed images, and a small color table is still how you get team colors, hit flashes, and quick programmer art. After that, a classic vector Asteroids game on the same setup: a line-list ship, a fixed timestep, rocks that split, and sound through SDL3's own audio streams. The first ship movement uses plain key checks so it flies quickly. A later part turns those checks into named actions (thrust, turn, fire, pause) bound to keys and gamepad buttons in a table, with rebinding and hot-plug. Every later part is **planned**. They will be released gradually, one part at a time. There are no dates.

| Part | Title | Status |
| --- | --- | --- |
| 1 | Window, device, pipeline, textured quad | this repo |
| 2 | Text: a font atlas | [this repo](docs/part-02-text.md) |
| 3 | Palettes | [this repo](docs/part-03-palettes.md) |
| 4 | Vector ship as a line list | planned |
| 5 | Fixed timestep, thrust, rotation, wrap (plain keys) | planned |
| 6 | Dynamic vertex buffer | planned |
| 7 | Bullets | planned |
| 8 | Actions: keys and gamepad | planned |
| 9 | Asteroids and splitting | planned |
| 10 | Collisions | planned |
| 11 | Score, lives, waves, UI | planned |
| 12 | Audio with core audio streams | planned |
| 13 | Juice: debris, shake, glow | planned |
| 14 | Polish and a shareable build | planned |

The per-part notes are in the [series outline](docs/series-outline.md).

## License

[MIT](LICENSE). The sample, the guide, the shaders, and the pictures in this repo are original.
