// Part 3 - palettes with SDL3 GPU. C++20, SDL3 core only.
// Build: cmake --build --preset debug --target palettes
// Shaders load from shaders/ next to the executable.
#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string>
#include <string_view>

namespace {

struct Vertex {
    float X, Y; // pixel position, origin top-left, y down
    float U, V;
};

struct Color {
    Uint8 R, G, B, A;
};

struct ShaderVariant {
    SDL_GPUShaderFormat Format;
    const char* Extension;
    const char* EntryPoint;
};

constexpr std::array<ShaderVariant, 3> kShaderVariants{{
    {SDL_GPU_SHADERFORMAT_SPIRV, "spv", "main"},
    {SDL_GPU_SHADERFORMAT_DXIL, "dxil", "main"},
    {SDL_GPU_SHADERFORMAT_MSL, "msl", "main0"},
}};

struct ShaderDesc {
    const char* Name;
    SDL_GPUShaderStage Stage;
    Uint32 Samplers;
    Uint32 UniformBuffers;
};

constexpr int kSpriteSize = 16;
constexpr int kColorCount = 8; // palette entries, index 0 is transparent
constexpr int kScale = 10;     // each sprite pixel is a 10x10 block on screen
constexpr float kDayNightSeconds = 3.0f;

// Programmer art: one character per pixel, and the character is the palette index.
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

// One byte per pixel: the palette index.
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

Color Mix(Color a, Color b, float t)
{
    const Uint8 ca[4] = {a.R, a.G, a.B, a.A};
    const Uint8 cb[4] = {b.R, b.G, b.B, b.A};
    Uint8 out[4];
    for (int i = 0; i < 4; ++i)
        out[i] = static_cast<Uint8>(std::lround(ca[i] + (cb[i] - ca[i]) * t));
    return {out[0], out[1], out[2], out[3]};
}

std::string BasePathFile(const char* relative)
{
    const char* base = SDL_GetBasePath();
    return std::string(base ? base : "") + relative;
}

SDL_GPUShader* LoadShader(SDL_GPUDevice* device, const ShaderDesc& desc)
{
    const SDL_GPUShaderFormat supported = SDL_GetGPUShaderFormats(device);
    for (const ShaderVariant& variant : kShaderVariants) {
        if (!(supported & variant.Format))
            continue;
        const std::string path = BasePathFile("shaders/") + desc.Name + "." + variant.Extension;
        size_t size = 0;
        void* code = SDL_LoadFile(path.c_str(), &size);
        if (!code)
            continue;

        SDL_GPUShaderCreateInfo info{};
        info.code_size = size;
        info.code = static_cast<const Uint8*>(code);
        info.entrypoint = variant.EntryPoint;
        info.format = variant.Format;
        info.stage = desc.Stage;
        info.num_samplers = desc.Samplers;
        info.num_uniform_buffers = desc.UniformBuffers;

        SDL_GPUShader* shader = SDL_CreateGPUShader(device, &info);
        SDL_free(code);
        if (!shader)
            SDL_Log("SDL_CreateGPUShader(%s): %s", path.c_str(), SDL_GetError());
        return shader;
    }
    SDL_Log("No usable shader variant for %s", desc.Name);
    return nullptr;
}

// CPU bytes -> transfer buffer -> copy pass -> new GPU buffer or texture.
// Same upload as Parts 1 and 2. Pass a buffer, or a texture, not both.
void Upload(SDL_GPUDevice* device, SDL_GPUBuffer* buffer, SDL_GPUTexture* texture,
            std::span<const Uint8> bytes, int width, int height)
{
    SDL_GPUTransferBufferCreateInfo transferInfo{};
    transferInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transferInfo.size = static_cast<Uint32>(bytes.size());
    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(device, &transferInfo);
    void* mapped = transfer ? SDL_MapGPUTransferBuffer(device, transfer, false) : nullptr;
    if (!mapped) {
        SDL_Log("Upload failed: %s", SDL_GetError());
        SDL_ReleaseGPUTransferBuffer(device, transfer);
        return;
    }
    SDL_memcpy(mapped, bytes.data(), bytes.size());
    SDL_UnmapGPUTransferBuffer(device, transfer);

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    if (buffer) {
        const SDL_GPUTransferBufferLocation source{transfer, 0};
        const SDL_GPUBufferRegion destination{buffer, 0, static_cast<Uint32>(bytes.size())};
        SDL_UploadToGPUBuffer(copy, &source, &destination, false);
    } else {
        SDL_GPUTextureTransferInfo source{};
        source.transfer_buffer = transfer;
        source.pixels_per_row = static_cast<Uint32>(width);
        source.rows_per_layer = static_cast<Uint32>(height);
        SDL_GPUTextureRegion destination{};
        destination.texture = texture;
        destination.w = static_cast<Uint32>(width);
        destination.h = static_cast<Uint32>(height);
        destination.d = 1;
        SDL_UploadToGPUTexture(copy, &source, &destination, false);
    }
    SDL_EndGPUCopyPass(copy);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(device, transfer);
}

SDL_GPUTexture* CreateSampledTexture(SDL_GPUDevice* device, SDL_GPUTextureFormat format, int width,
                                     int height)
{
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = format;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = static_cast<Uint32>(width);
    info.height = static_cast<Uint32>(height);
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    SDL_GPUTexture* texture = SDL_CreateGPUTexture(device, &info);
    if (!texture)
        SDL_Log("SDL_CreateGPUTexture: %s", SDL_GetError());
    return texture;
}

SDL_GPUGraphicsPipeline* CreatePipeline(SDL_GPUDevice* device, SDL_Window* window,
                                        SDL_GPUShader* vertexShader,
                                        SDL_GPUShader* fragmentShader)
{
    SDL_GPUColorTargetDescription colorTarget{};
    colorTarget.format = SDL_GetGPUSwapchainTextureFormat(device, window);
    colorTarget.blend_state.enable_blend = true;
    colorTarget.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    colorTarget.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    colorTarget.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    colorTarget.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    colorTarget.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    colorTarget.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;

    SDL_GPUVertexBufferDescription vertexBuffer{};
    vertexBuffer.slot = 0;
    vertexBuffer.pitch = sizeof(Vertex);
    vertexBuffer.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;

    const std::array<SDL_GPUVertexAttribute, 2> attributes{{
        {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(Vertex, X)},
        {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(Vertex, U)},
    }};

    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vertexShader;
    info.fragment_shader = fragmentShader;
    info.vertex_input_state.vertex_buffer_descriptions = &vertexBuffer;
    info.vertex_input_state.num_vertex_buffers = 1;
    info.vertex_input_state.vertex_attributes = attributes.data();
    info.vertex_input_state.num_vertex_attributes = static_cast<Uint32>(attributes.size());
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    info.target_info.color_target_descriptions = &colorTarget;
    info.target_info.num_color_targets = 1;

    SDL_GPUGraphicsPipeline* pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
    if (!pipeline)
        SDL_Log("SDL_CreateGPUGraphicsPipeline: %s", SDL_GetError());
    return pipeline;
}

void WriteQuad(std::span<Vertex> out, float x, float y, float size)
{
    const Vertex quad[6] = {
        {x, y, 0, 0},        {x + size, y, 1, 0},        {x + size, y + size, 1, 1},
        {x, y, 0, 0},        {x + size, y + size, 1, 1}, {x, y + size, 0, 1},
    };
    std::copy(quad, quad + 6, out.begin());
}

struct ScreenUniforms {
    float Width, Height, Pad0, Pad1;
};

struct PaletteUniforms {
    float Row, Pad0, Pad1, Pad2;
};

} // namespace

int main(int, char**)
{
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("SDL_Init: %s", SDL_GetError());
        return 1;
    }
    SDL_Window* window = SDL_CreateWindow("SDL3 GPU palettes", 960, 540, SDL_WINDOW_RESIZABLE);
    SDL_GPUDevice* device = SDL_CreateGPUDevice(
        SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_MSL, true,
        nullptr);
    if (!window || !device || !SDL_ClaimWindowForGPUDevice(device, window)) {
        SDL_Log("GPU setup failed: %s", SDL_GetError());
        return 1;
    }
    SDL_Log("GPU driver: %s", SDL_GetGPUDeviceDriver(device));
    SDL_HideCursor(); // keep the mouse pointer off the sprites

    const auto indexes = MakeIndexGrid();
    for (std::string_view row : kShip)
        SDL_Log("%.*s", static_cast<int>(row.size()), row.data());
    SDL_Log("Index grid: %zu bytes. One palette: %zu bytes. One RGBA copy: %d bytes.",
            sizeof(indexes), sizeof(Palette), kSpriteSize * kSpriteSize * 4);

    // The index texture: one byte per pixel, uploaded once.
    SDL_GPUTexture* indexTexture =
        CreateSampledTexture(device, SDL_GPU_TEXTUREFORMAT_R8_UNORM, kSpriteSize, kSpriteSize);
    Upload(device, nullptr, indexTexture, indexes, kSpriteSize, kSpriteSize);

    // The palette texture: one texel per color, one row per palette.
    SDL_GPUTexture* paletteTexture = CreateSampledTexture(
        device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, kColorCount, kPaletteRows);
    SDL_GPUTransferBufferCreateInfo paletteTransferInfo{};
    paletteTransferInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    paletteTransferInfo.size = sizeof(Palette) * kPaletteRows;
    SDL_GPUTransferBuffer* paletteTransfer =
        SDL_CreateGPUTransferBuffer(device, &paletteTransferInfo);

    SDL_GPUShader* vertexShader =
        LoadShader(device, {"Palette.vert", SDL_GPU_SHADERSTAGE_VERTEX, 0, 1});
    SDL_GPUShader* fragmentShader =
        LoadShader(device, {"Palette.frag", SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1});
    SDL_GPUGraphicsPipeline* pipeline =
        (vertexShader && fragmentShader)
            ? CreatePipeline(device, window, vertexShader, fragmentShader)
            : nullptr;
    SDL_ReleaseGPUShader(device, vertexShader);
    SDL_ReleaseGPUShader(device, fragmentShader);

    // Four ships side by side, six vertices each. Built once, never moved.
    constexpr int kShips = 4;
    constexpr float kShipPixels = kSpriteSize * kScale;
    constexpr float kGap = 40.0f;
    const float left = (960.0f - (kShips * kShipPixels + (kShips - 1) * kGap)) / 2.0f;
    const float top = (540.0f - kShipPixels) / 2.0f;
    std::array<Vertex, kShips * 6> vertices{};
    for (int i = 0; i < kShips; ++i)
        WriteQuad(std::span<Vertex>(vertices).subspan(i * 6, 6),
                  left + i * (kShipPixels + kGap), top, kShipPixels);
    SDL_GPUBufferCreateInfo vertexBufferInfo{};
    vertexBufferInfo.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    vertexBufferInfo.size = static_cast<Uint32>(sizeof(vertices));
    SDL_GPUBuffer* vertexBuffer = SDL_CreateGPUBuffer(device, &vertexBufferInfo);
    Upload(device, vertexBuffer, nullptr, std::span<const Uint8>(
               reinterpret_cast<const Uint8*>(vertices.data()), sizeof(vertices)), 0, 0);

    SDL_GPUSamplerCreateInfo samplerInfo{};
    samplerInfo.min_filter = SDL_GPU_FILTER_NEAREST; // never blend indexes or palette entries
    samplerInfo.mag_filter = SDL_GPU_FILTER_NEAREST;
    samplerInfo.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    samplerInfo.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    samplerInfo.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    samplerInfo.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    SDL_GPUSampler* sampler = SDL_CreateGPUSampler(device, &samplerInfo);

    if (!indexTexture || !paletteTexture || !paletteTransfer || !pipeline || !vertexBuffer ||
        !sampler) {
        SDL_Log("Palette setup failed: %s", SDL_GetError());
        return 1;
    }

    const char* framesEnv = SDL_getenv("GUIDE_FRAMES");
    const int maxFrames = framesEnv ? SDL_atoi(framesEnv) : 0;
    int frame = 0;
    bool running = true;
    bool flash = false;
    bool fWasDown = false;
    const Uint64 startTicks = SDL_GetTicksNS();

    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT)
                running = false;
        }

        const bool fDown = SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_F];
        if (fDown && !fWasDown)
            flash = !flash;
        fWasDown = fDown;

        // Day -> night -> day. One number, 0 (day) to 1 (night).
        const float seconds = static_cast<float>(SDL_GetTicksNS() - startTicks) / 1.0e9f;
        const float night = 0.5f - 0.5f * std::cos(seconds * 2.0f * SDL_PI_F / kDayNightSeconds);

        // Build the palette rows on the CPU: the five fixed palettes, then the day/night row.
        std::array<Palette, kPaletteRows> rows{};
        for (int r = 0; r < kDayNight; ++r)
            rows[r] = kPalettes[r];
        for (int i = 0; i < kColorCount; ++i)
            rows[kDayNight][i] = Mix(kPalettes[kBlue][i], kPalettes[kNight][i], night);
        void* mapped = SDL_MapGPUTransferBuffer(device, paletteTransfer, true);
        if (mapped) {
            SDL_memcpy(mapped, rows.data(), sizeof(rows));
            SDL_UnmapGPUTransferBuffer(device, paletteTransfer);
        }

        // Which palette row each ship uses.
        const std::array<int, kShips> shipRows{{kBlue, kRed, flash ? kFlash : kGreen, kDayNight}};

        SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device);
        SDL_GPUTexture* swapchain = nullptr;
        Uint32 width = 0;
        Uint32 height = 0;
        if (!cmd || !SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window, &swapchain, &width, &height)) {
            SDL_Log("Frame setup failed: %s", SDL_GetError());
            if (cmd)
                SDL_CancelGPUCommandBuffer(cmd);
            break;
        }

        // Copy the palette rows into the palette texture, before the render pass.
        SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTextureTransferInfo paletteSource{};
        paletteSource.transfer_buffer = paletteTransfer;
        paletteSource.pixels_per_row = kColorCount;
        paletteSource.rows_per_layer = kPaletteRows;
        SDL_GPUTextureRegion paletteDestination{};
        paletteDestination.texture = paletteTexture;
        paletteDestination.w = kColorCount;
        paletteDestination.h = kPaletteRows;
        paletteDestination.d = 1;
        SDL_UploadToGPUTexture(copy, &paletteSource, &paletteDestination, true);
        SDL_EndGPUCopyPass(copy);

        if (swapchain) {
            const ScreenUniforms screen{static_cast<float>(width), static_cast<float>(height), 0, 0};
            SDL_PushGPUVertexUniformData(cmd, 0, &screen, sizeof(screen));

            SDL_GPUColorTargetInfo target{};
            target.texture = swapchain;
            target.clear_color = SDL_FColor{0.08f, 0.09f, 0.12f, 1.0f};
            target.load_op = SDL_GPU_LOADOP_CLEAR;
            target.store_op = SDL_GPU_STOREOP_STORE;

            SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &target, 1, nullptr);
            SDL_BindGPUGraphicsPipeline(pass, pipeline);
            const SDL_GPUBufferBinding vertexBinding{vertexBuffer, 0};
            SDL_BindGPUVertexBuffers(pass, 0, &vertexBinding, 1);
            const std::array<SDL_GPUTextureSamplerBinding, 2> textures{{
                {indexTexture, sampler},
                {paletteTexture, sampler},
            }};
            SDL_BindGPUFragmentSamplers(pass, 0, textures.data(),
                                        static_cast<Uint32>(textures.size()));

            for (int i = 0; i < kShips; ++i) {
                const PaletteUniforms choice{static_cast<float>(shipRows[i]), 0, 0, 0};
                SDL_PushGPUFragmentUniformData(cmd, 0, &choice, sizeof(choice));
                SDL_DrawGPUPrimitives(pass, 6, 1, static_cast<Uint32>(i * 6), 0);
            }
            SDL_EndGPURenderPass(pass);
        }

        SDL_SubmitGPUCommandBuffer(cmd);

        if (maxFrames > 0 && ++frame >= maxFrames)
            running = false;
    }

    SDL_WaitForGPUIdle(device);
    SDL_ReleaseGPUSampler(device, sampler);
    SDL_ReleaseGPUBuffer(device, vertexBuffer);
    SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
    SDL_ReleaseGPUTransferBuffer(device, paletteTransfer);
    SDL_ReleaseGPUTexture(device, paletteTexture);
    SDL_ReleaseGPUTexture(device, indexTexture);
    SDL_ReleaseWindowFromGPUDevice(device, window);
    SDL_DestroyGPUDevice(device);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
