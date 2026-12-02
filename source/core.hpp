#pragma once

#include <SDL3/SDL.h>
#include <libretro.h>
#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>
#include "palettes.hpp"

using Buttons = std::array<uint16_t, 4>;
using Bytes = std::vector<uint8_t>;
namespace fs = std::filesystem;

struct FighterSprite {
    unsigned width = 0, height = 0;
    Bytes pixels;
};

std::string sha256(const Bytes& bytes);
Bytes fileBytes(const fs::path& path, size_t limit);
Bytes gameBytes(const fs::path& rom, const fs::path& patch, bool english);
std::string utf8(const fs::path& path);
fs::path pathFromUtf8(std::string_view path);

class Core {
public:
    Core() = default;
    ~Core();
    Core(const Core&) = delete;
    Core& operator=(const Core&) = delete;

    void open(const fs::path& library, Bytes rom, SDL_Renderer* renderer, bool sound);
    void frame(const Buttons& inputs, bool show, bool sound);
    void render(SDL_Renderer* renderer);
    void clearAudio();
    void isolateBackdrop(bool enabled);
    bool menuWave() const { return hasWave && hasWave(); }
    SDL_Texture* frameTexture() const { return texture; }
    void setPalettes(const MatchPalettes& settings);
    bool choosePreviewFighter(const Fighter& fighter);
    FighterSprite captureFighter(const Fighter& fighter);
    bool save(void* data, size_t len) const { return serialize(data, len); }
    bool load(const void* data, size_t len) { return unserialize(data, len); }
    size_t stateSize() const { return serializeSize(); }
    uint32_t syncChecksum() const;
    retro_system_av_info av{};

private:
    template<class T> void resolve(T& function, const char* name);
    static bool environment(unsigned cmd, void* value);
    static void video(const void* data, unsigned width, unsigned height, size_t pitch);
    static size_t audio(const int16_t* data, size_t frames);
    static int16_t input(unsigned port, unsigned device, unsigned index, unsigned id);
    static const uint16_t* fighterPalette(unsigned player, unsigned character, unsigned costume);

    static Core* current;
    SDL_SharedObject* module = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_Texture* texture = nullptr;
    SDL_AudioStream* stream = nullptr;
    Bytes rom;
    MatchPalettes palettes{};
    retro_game_info_ext cartridgeInfo{};
    Buttons held{};
    bool initialized = false, loaded = false, show = false, sound = false;
    unsigned width = 0, height = 0;
    SDL_PixelFormat format = SDL_PIXELFORMAT_XRGB1555;
    decltype(&retro_run) run = nullptr;
    decltype(&retro_unload_game) unload = nullptr;
    decltype(&retro_deinit) deinit = nullptr;
    decltype(&retro_serialize_size) serializeSize = nullptr;
    decltype(&retro_serialize) serialize = nullptr;
    decltype(&retro_unserialize) unserialize = nullptr;
    decltype(&retro_get_memory_data) memory = nullptr;
    decltype(&retro_get_memory_size) memorySize = nullptr;
    void (*setBackdrop)(int) = nullptr;
    int (*hasWave)() = nullptr;
    void (*setFighterLookup)(decltype(&fighterPalette)) = nullptr;
    int (*readFighterSprite)(unsigned, uint8_t*, size_t, unsigned*, unsigned*) = nullptr;
};
