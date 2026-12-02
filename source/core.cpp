#include "core.hpp"
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <fstream>
#include <stdexcept>

namespace {
constexpr auto originalHash = "c39d52b2e2298b3784ada3de70d64b26b67e172114c7d18494faad70fc4d7c06";
constexpr auto translationHash = "f82b1326c59133b823f59adbff1844ab6e74569d5bbebc29954bdd683c1859d2";
constexpr auto contentName = "makyou-link-cartridge";
constexpr auto contentPath = "makyou-link-cartridge.bin";

void RETRO_CALLCONV logCore(retro_log_level level, const char* format, ...) {
    if (level < RETRO_LOG_WARN) return;
    va_list args;
    va_start(args, format);
    std::vfprintf(stderr, format, args);
    va_end(args);
}
}

std::string utf8(const fs::path& path) {
    const auto value = path.u8string();
    return {value.begin(), value.end()};
}

fs::path pathFromUtf8(std::string_view path) {
    return fs::path(std::u8string(path.begin(), path.end()));
}

Bytes fileBytes(const fs::path& path, size_t limit) {
    if (path.empty()) throw std::runtime_error("Choose the required file first.");
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto length = file.tellg();
    if (length <= 0 || static_cast<uint64_t>(length) > limit)
        throw std::runtime_error("Could not read a supported file at " + utf8(path));
    Bytes bytes(static_cast<size_t>(length));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(bytes.data()), length))
        throw std::runtime_error("Could not read " + utf8(path));
    return bytes;
}

std::string sha256(const Bytes& bytes) {
    BCRYPT_ALG_HANDLE algorithm{};
    std::array<uint8_t, 32> hash{};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        throw std::runtime_error("Windows could not initialize SHA-256.");
    const auto status = BCryptHash(algorithm, nullptr, 0, const_cast<PUCHAR>(bytes.data()),
        static_cast<ULONG>(bytes.size()), hash.data(), static_cast<ULONG>(hash.size()));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (status < 0) throw std::runtime_error("Windows could not hash the file.");
    std::string result;
    constexpr char hex[] = "0123456789abcdef";
    for (uint8_t byte : hash) {
        result += hex[byte >> 4];
        result += hex[byte & 15];
    }
    return result;
}

Bytes gameBytes(const fs::path& romPath, const fs::path& patchPath, bool english) {
    auto rom = fileBytes(romPath, 4 * 1024 * 1024);
    if (sha256(rom) != originalHash)
        throw std::runtime_error("Choose the supported unpatched Japanese .md ROM.");
    if (!english) return rom;
    const auto patch = fileBytes(patchPath, 4 * 1024 * 1024);
    if (sha256(patch) != translationHash)
        throw std::runtime_error("Choose the supported Yu Yu Hakusho English IPS patch.");
    size_t cursor = 5;
    auto number = [&](size_t count) {
        if (patch.size() - cursor < count) throw std::runtime_error("Incomplete IPS patch.");
        size_t value = 0;
        while (count--) value = (value << 8) | patch[cursor++];
        return value;
    };
    while (true) {
        const auto offset = number(3);
        if (offset == 0x454f46) break;
        const auto length = number(2);
        const auto count = length ? length : number(2);
        if (offset + count > 4 * 1024 * 1024)
            throw std::runtime_error("IPS output is too large.");
        if (offset + count > rom.size()) rom.resize(offset + count);
        if (length) {
            if (patch.size() - cursor < length) throw std::runtime_error("Incomplete IPS record.");
            std::copy_n(patch.data() + cursor, length, rom.data() + offset);
            cursor += length;
        } else {
            std::fill_n(rom.data() + offset, count, static_cast<uint8_t>(number(1)));
        }
    }
    if (patch.size() - cursor == 3) {
        const auto size = number(3);
        if (size > 4 * 1024 * 1024) throw std::runtime_error("IPS output is too large.");
        rom.resize(size);
    }
    if (cursor != patch.size()) throw std::runtime_error("Unexpected data after IPS end.");
    return rom;
}

Core* Core::current = nullptr;

template<class T> void Core::resolve(T& function, const char* name) {
    function = reinterpret_cast<T>(SDL_LoadFunction(module, name));
    if (!function) throw std::runtime_error(std::string("The Genesis core is missing ") + name);
}

void Core::open(const fs::path& library, Bytes image, SDL_Renderer* target, bool soundEnabled) {
    rom = std::move(image);
    cartridgeInfo.full_path = contentPath;
    cartridgeInfo.dir = "";
    cartridgeInfo.name = contentName;
    cartridgeInfo.ext = "bin";
    cartridgeInfo.data = rom.data();
    cartridgeInfo.size = rom.size();
    cartridgeInfo.persistent_data = true;
    renderer = target;
    current = this;
    module = SDL_LoadObject(utf8(library).c_str());
    if (!module) throw std::runtime_error(std::string("Could not open the Genesis core. ") + SDL_GetError());
    decltype(&retro_api_version) version;
    decltype(&retro_init) init;
    decltype(&retro_get_system_av_info) getAV;
    decltype(&retro_load_game) loadGame;
    decltype(&retro_set_controller_port_device) setController;
    decltype(&retro_set_environment) setEnv;
    decltype(&retro_set_video_refresh) setVideo;
    decltype(&retro_set_audio_sample) setAudio;
    decltype(&retro_set_audio_sample_batch) setBatch;
    decltype(&retro_set_input_poll) setPoll;
    decltype(&retro_set_input_state) setInput;
    resolve(version, "retro_api_version");
    resolve(init, "retro_init");
    resolve(getAV, "retro_get_system_av_info");
    resolve(loadGame, "retro_load_game");
    resolve(setController, "retro_set_controller_port_device");
    resolve(setEnv, "retro_set_environment");
    resolve(setVideo, "retro_set_video_refresh");
    resolve(setAudio, "retro_set_audio_sample");
    resolve(setBatch, "retro_set_audio_sample_batch");
    resolve(setPoll, "retro_set_input_poll");
    resolve(setInput, "retro_set_input_state");
    resolve(run, "retro_run");
    resolve(unload, "retro_unload_game");
    resolve(deinit, "retro_deinit");
    resolve(serializeSize, "retro_serialize_size");
    resolve(serialize, "retro_serialize");
    resolve(unserialize, "retro_unserialize");
    resolve(memory, "retro_get_memory_data");
    resolve(memorySize, "retro_get_memory_size");
    setBackdrop = reinterpret_cast<decltype(setBackdrop)>(SDL_LoadFunction(module, "makyou_set_backdrop"));
    hasWave = reinterpret_cast<decltype(hasWave)>(SDL_LoadFunction(module, "makyou_has_menu_wave"));
    setFighterLookup = reinterpret_cast<decltype(setFighterLookup)>(SDL_LoadFunction(module, "makyou_set_fighter_palettes"));
    readFighterSprite = reinterpret_cast<decltype(readFighterSprite)>(SDL_LoadFunction(module, "makyou_read_fighter_sprite"));
    if (version() != RETRO_API_VERSION) throw std::runtime_error("Unsupported libretro API version.");
    setEnv(environment);
    setVideo(video);
    setAudio([](int16_t left, int16_t right) { const int16_t sample[] = {left, right}; audio(sample, 1); });
    setBatch(audio);
    setPoll([] {});
    setInput(input);
    init();
    initialized = true;
    const retro_game_info game{contentPath, rom.data(), rom.size(), nullptr};
    if (!loadGame(&game)) throw std::runtime_error("The Genesis core could not boot the ROM.");
    loaded = true;
    setController(1, RETRO_DEVICE_NONE);
    setController(0, RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD, 6));
    getAV(&av);
    if (soundEnabled) {
        const SDL_AudioSpec spec{SDL_AUDIO_S16, 2, static_cast<int>(av.timing.sample_rate + 0.5)};
        stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
        if (stream) SDL_ResumeAudioStreamDevice(stream);
    }
}

Core::~Core() {
    if (setBackdrop) setBackdrop(0);
    if (setFighterLookup) setFighterLookup(nullptr);
    if (loaded) unload();
    if (initialized) deinit();
    if (stream) SDL_DestroyAudioStream(stream);
    if (texture) SDL_DestroyTexture(texture);
    if (module) SDL_UnloadObject(module);
    if (current == this) current = nullptr;
}

bool Core::environment(unsigned cmd, void* value) {
    switch (cmd) {
    case RETRO_ENVIRONMENT_SET_CONTENT_INFO_OVERRIDE:
        return true;
    case RETRO_ENVIRONMENT_GET_GAME_INFO_EXT:
        *static_cast<const retro_game_info_ext**>(value) = &current->cartridgeInfo;
        return true;
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
        static_cast<retro_log_callback*>(value)->log = logCore;
        return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
        const auto pixel = *static_cast<retro_pixel_format*>(value);
        switch (pixel) {
        case RETRO_PIXEL_FORMAT_RGB565: current->format = SDL_PIXELFORMAT_RGB565; return true;
        case RETRO_PIXEL_FORMAT_XRGB8888: current->format = SDL_PIXELFORMAT_XRGB8888; return true;
        case RETRO_PIXEL_FORMAT_0RGB1555: current->format = SDL_PIXELFORMAT_XRGB1555; return true;
        default: return false;
        }
    }
    case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE:
        static_cast<retro_variable*>(value)->value = nullptr;
        return false;
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        *static_cast<bool*>(value) = false;
        return true;
    case RETRO_ENVIRONMENT_GET_CAN_DUPE:
        *static_cast<bool*>(value) = true;
        return true;
    case RETRO_ENVIRONMENT_GET_LANGUAGE:
        *static_cast<unsigned*>(value) = RETRO_LANGUAGE_ENGLISH;
        return true;
    case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
    case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
    case RETRO_ENVIRONMENT_SET_GEOMETRY:
    case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL:
        return true;
    default:
        return false;
    }
}

void Core::video(const void* data, unsigned w, unsigned h, size_t pitch) {
    auto& c = *current;
    if (!c.show || !data || !c.renderer) return;
    if (!c.texture || c.width != w || c.height != h) {
        SDL_DestroyTexture(c.texture);
        c.texture = SDL_CreateTexture(c.renderer, c.format, SDL_TEXTUREACCESS_STREAMING, w, h);
        if (c.texture) {
            SDL_SetTextureScaleMode(c.texture, SDL_SCALEMODE_NEAREST);
            SDL_SetTextureBlendMode(c.texture, SDL_BLENDMODE_BLEND);
        }
        c.width = w;
        c.height = h;
    }
    if (c.texture) SDL_UpdateTexture(c.texture, nullptr, data, static_cast<int>(pitch));
}

size_t Core::audio(const int16_t* data, size_t frames) {
    auto& c = *current;
    if (c.sound && c.stream) {
        if (SDL_GetAudioStreamQueued(c.stream) > c.av.timing.sample_rate * 0.6)
            SDL_ClearAudioStream(c.stream);
        SDL_PutAudioStreamData(c.stream, data, static_cast<int>(frames * 4));
    }
    return frames;
}

int16_t Core::input(unsigned port, unsigned device, unsigned, unsigned id) {
    if (port >= current->held.size() || device != RETRO_DEVICE_JOYPAD) return 0;
    const auto mask = current->held[port];
    if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return static_cast<int16_t>(mask);
    return id < 16 && (mask & (1u << id)) ? 1 : 0;
}

void Core::frame(const Buttons& inputs, bool display, bool playSound) {
    held = inputs;
    show = display;
    sound = playSound;
    run();
}

void Core::render(SDL_Renderer* target) {
    if (!texture) return;
    int widthPixels = 0, heightPixels = 0;
    SDL_GetCurrentRenderOutputSize(target, &widthPixels, &heightPixels);
    constexpr float aspect = 4.0f / 3.0f;
    const float boxWidth = std::min(static_cast<float>(widthPixels), heightPixels * aspect);
    const float boxHeight = boxWidth / aspect;
    const SDL_FRect box{(widthPixels - boxWidth) * 0.5f, (heightPixels - boxHeight) * 0.5f,
        boxWidth, boxHeight};
    SDL_RenderTexture(target, texture, nullptr, &box);
}

void Core::clearAudio() {
    if (stream) SDL_ClearAudioStream(stream);
}

void Core::isolateBackdrop(bool enabled) {
    if (setBackdrop) setBackdrop(enabled);
}

void Core::setPalettes(const MatchPalettes& settings) {
    palettes = settings;
    const bool custom = std::ranges::any_of(palettes, [](const auto& roster) {
        return std::ranges::any_of(roster, [](const auto& costumes) {
            return std::ranges::any_of(costumes, [](const auto& colors) { return !usesStock(colors); });
        });
    });
    if (setFighterLookup) setFighterLookup(custom ? fighterPalette : nullptr);
}

const uint16_t* Core::fighterPalette(unsigned player, unsigned character, unsigned costume) {
    if (player >= current->palettes.size() || costume >= costumeButtons.size()) return nullptr;
    const auto fighter = std::ranges::find(fighters, character, &Fighter::actorMarker);
    if (fighter == fighters.end()) return nullptr;
    const auto& colors = current->palettes[player][fighter - fighters.begin()][costume];
    return usesStock(colors) ? nullptr : colors.data();
}

bool Core::choosePreviewFighter(const Fighter& fighter) {
    if (!hasWave || !hasWave() || memorySize(RETRO_MEMORY_SYSTEM_RAM) < 0x8616) return false;
    auto* ram = static_cast<uint8_t*>(memory(RETRO_MEMORY_SYSTEM_RAM));
    if (!ram) return false;
    uint16_t cursor = 0;
    std::memcpy(&cursor, ram + 0x8612, sizeof cursor);
    if (cursor < 1 || cursor > fighters.size()) return false;
    // The preview uses its own cartridge session. Set its P1 cursor and
    // highlighted fighter together, then let the game's input confirm it.
    std::memcpy(ram + 0x8612, &fighter.selection, sizeof cursor);
    std::memcpy(ram + 0x8614, &fighter.selection, sizeof cursor);
    return true;
}

FighterSprite Core::captureFighter(const Fighter& fighter) {
    FighterSprite sprite;
    if (!readFighterSprite) return sprite;
    std::array<uint8_t, 144 * 160> pixels{};
    unsigned fullWidth = 0, fullHeight = 0;
    if (!readFighterSprite(fighter.actorMarker, pixels.data(), pixels.size(), &fullWidth, &fullHeight) ||
        fullWidth > 144 || fullHeight > 160) return sprite;
    unsigned left = fullWidth, top = fullHeight, right = 0, bottom = 0;
    for (unsigned y = 0; y < fullHeight; ++y) {
        for (unsigned x = 0; x < fullWidth; ++x) {
            if (!pixels[y * fullWidth + x]) continue;
            left = std::min(left, x);
            top = std::min(top, y);
            right = std::max(right, x + 1);
            bottom = std::max(bottom, y + 1);
        }
    }
    if (left >= right || top >= bottom) return sprite;
    sprite.width = right - left;
    sprite.height = bottom - top;
    sprite.pixels.reserve(sprite.width * sprite.height);
    for (unsigned y = top; y < bottom; ++y) {
        const auto row = pixels.begin() + y * fullWidth;
        sprite.pixels.insert(sprite.pixels.end(), row + left, row + right);
    }
    return sprite;
}

uint32_t Core::syncChecksum() const {
    // The core's full state includes native Z80 callback pointers and per-process audio data.
    // Each peer keeps its own rollback snapshots. Compare game RAM across peers.
    return SDL_crc32(0, memory(RETRO_MEMORY_SYSTEM_RAM), memorySize(RETRO_MEMORY_SYSTEM_RAM));
}
