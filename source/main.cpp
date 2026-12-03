#include "controls.hpp"
#include "discord.hpp"
#include "net.hpp"
#include "preview.hpp"
#include <SDL3/SDL_main.h>
#include <backends/imgui_impl_sdl3.h>
#include <backends/imgui_impl_sdlrenderer3.h>
#include <windows.h>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>

namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr auto title = "Makyou Toususen launcher";
constexpr ImVec4 ink{0.89f, 0.94f, 0.97f, 1};
constexpr ImVec4 muted{0.57f, 0.68f, 0.73f, 1};
constexpr ImVec4 aqua{0.47f, 0.90f, 0.78f, 1};
constexpr ImVec4 amber{0.99f, 0.73f, 0.43f, 1};
constexpr ImVec4 spirit{0.42f, 0.92f, 0.93f, 1};
constexpr ImVec4 violet{0.78f, 0.71f, 0.96f, 1};

struct Settings {
    fs::path rom;
    fs::path patch;
    bool english = false;
    bool customRelay = false;
    char name[25] = "Player";
    char relay[129] = "127.0.0.1";
    char discordApp[21]{};
    std::array<Profile, 4> profiles{defaultProfile(), defaultProfile(), defaultProfile(), defaultProfile()};
    MatchPalettes palettes{};
    void read(const fs::path& path) {
        std::ifstream input(path);
        std::string key, value;
        while (input >> key) {
            if (key == "rom" && input >> std::quoted(value)) rom = pathFromUtf8(value);
            else if (key == "patch" && input >> std::quoted(value)) patch = pathFromUtf8(value);
            else if (key == "name" && input >> std::quoted(value)) SDL_strlcpy(name, value.c_str(), sizeof name);
            else if (key == "relay" && input >> std::quoted(value)) SDL_strlcpy(relay, value.c_str(), sizeof relay);
            else if (key == "customrelay") input >> customRelay;
            else if (key == "discordapp" && input >> std::quoted(value) && DiscordPresence::validApplicationId(value))
                SDL_strlcpy(discordApp, value.c_str(), sizeof discordApp);
            else if (key == "english") input >> english;
            else if (key == "palette" || key == "costume") {
                std::string line;
                std::getline(input, line);
                std::istringstream entry(line);
                size_t player = 0, fighter = 0, variant = 0;
                FighterPalette colors{};
                entry >> player >> fighter;
                if (key == "costume") entry >> variant;
                entry >> std::hex;
                for (auto& color : colors) entry >> color;
                if (entry && player < palettes.size() && fighter < fighters.size() &&
                    variant < costumeButtons.size() && (usesStock(colors) || !paletteIssue(colors))) {
                    if (key == "palette") palettes[player][fighter].fill(colors);
                    else palettes[player][fighter][variant] = colors;
                }
                continue;
            }
            else if (key == "profile") {
                int slot = 0;
                input >> slot;
                if (slot >= 0 && slot < 4) {
                    auto profile = profiles[slot];
                    for (int& button : profile) input >> button;
                    if (input && std::ranges::all_of(profile, [](int b) {
                        return b >= SDL_GAMEPAD_BUTTON_INVALID && b < SDL_GAMEPAD_BUTTON_COUNT;
                    })) profiles[slot] = profile;
                }
            }
            input.ignore(8000, '\n');
        }
    }
    bool write(const fs::path& path) const {
        auto temp = path;
        temp += L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
        std::ofstream output(temp, std::ios::trunc);
        output << "rom " << std::quoted(utf8(rom)) << "\npatch " << std::quoted(utf8(patch))
            << "\nname " << std::quoted(name) << "\nrelay " << std::quoted(relay)
            << "\ncustomrelay " << customRelay
            << "\ndiscordapp " << std::quoted(discordApp) << "\nenglish " << english << '\n';
        for (size_t i = 0; i < profiles.size(); ++i) {
            output << "profile " << i;
            for (int button : profiles[i]) output << ' ' << button;
            output << '\n';
        }
        for (size_t player = 0; player < palettes.size(); ++player) {
            for (size_t fighter = 0; fighter < fighters.size(); ++fighter) {
                for (size_t variant = 0; variant < costumeButtons.size(); ++variant) {
                    const auto& colors = palettes[player][fighter][variant];
                    if (usesStock(colors)) continue;
                    output << "costume " << player << ' ' << fighter << ' ' << variant << std::hex;
                    for (uint16_t color : colors) output << ' ' << color;
                    output << std::dec << '\n';
                }
            }
        }
        output.close();
        return output && MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    }
};

void theme() {
    auto& style = ImGui::GetStyle();
    style.WindowRounding = 0;
    style.ChildRounding = 11;
    style.FrameRounding = 7;
    style.PopupRounding = 8;
    style.TabRounding = 6;
    style.ScrollbarRounding = 6;
    style.WindowPadding = {24, 18};
    style.FramePadding = {12, 8};
    style.ItemSpacing = {10, 9};
    style.CellPadding = {10, 3};
    style.ChildBorderSize = 1;
    style.WindowBorderSize = 0;
    auto& c = style.Colors;
    c[ImGuiCol_Text] = ink;
    c[ImGuiCol_TextDisabled] = muted;
    c[ImGuiCol_WindowBg] = {0.045f, 0.075f, 0.105f, 1};
    c[ImGuiCol_ChildBg] = {0.068f, 0.108f, 0.145f, 1};
    c[ImGuiCol_PopupBg] = {0.08f, 0.13f, 0.17f, 1};
    c[ImGuiCol_Border] = {0.16f, 0.24f, 0.28f, 1};
    c[ImGuiCol_FrameBg] = {0.10f, 0.16f, 0.20f, 1};
    c[ImGuiCol_FrameBgHovered] = {0.14f, 0.25f, 0.28f, 1};
    c[ImGuiCol_FrameBgActive] = {0.14f, 0.29f, 0.31f, 1};
    c[ImGuiCol_Button] = {0.12f, 0.21f, 0.25f, 1};
    c[ImGuiCol_ButtonHovered] = {0.15f, 0.32f, 0.34f, 1};
    c[ImGuiCol_ButtonActive] = {0.19f, 0.39f, 0.40f, 1};
    c[ImGuiCol_Header] = {0.13f, 0.23f, 0.26f, 1};
    c[ImGuiCol_HeaderHovered] = {0.19f, 0.32f, 0.34f, 1};
    c[ImGuiCol_HeaderActive] = {0.18f, 0.35f, 0.37f, 1};
    c[ImGuiCol_CheckMark] = aqua;
    c[ImGuiCol_NavCursor] = aqua;
    c[ImGuiCol_TableHeaderBg] = {0.12f, 0.19f, 0.23f, 1};
}

void launcherTheme() {
    auto& style = ImGui::GetStyle();
    style.WindowPadding = {25, 18};
    style.FramePadding = {14, 8};
    style.ItemSpacing = {12, 10};
    auto& c = style.Colors;
    c[ImGuiCol_Text] = {0.94f, 0.95f, 1, 1};
    c[ImGuiCol_TextDisabled] = {0.67f, 0.69f, 0.79f, 1};
    c[ImGuiCol_WindowBg] = {0.050f, 0.050f, 0.093f, 1};
    c[ImGuiCol_ChildBg] = {0.090f, 0.088f, 0.147f, 1};
    c[ImGuiCol_PopupBg] = {0.105f, 0.108f, 0.183f, 1};
    c[ImGuiCol_Border] = {0.18f, 0.18f, 0.30f, 1};
    c[ImGuiCol_Separator] = c[ImGuiCol_Border];
    c[ImGuiCol_FrameBg] = {0.13f, 0.13f, 0.21f, 1};
    c[ImGuiCol_FrameBgHovered] = {0.18f, 0.19f, 0.29f, 1};
    c[ImGuiCol_FrameBgActive] = {0.20f, 0.23f, 0.33f, 1};
    c[ImGuiCol_Button] = {0.16f, 0.16f, 0.26f, 1};
    c[ImGuiCol_ButtonHovered] = {0.23f, 0.25f, 0.38f, 1};
    c[ImGuiCol_ButtonActive] = {0.26f, 0.32f, 0.43f, 1};
    c[ImGuiCol_Header] = {0.14f, 0.23f, 0.30f, 1};
    c[ImGuiCol_HeaderHovered] = {0.17f, 0.29f, 0.36f, 1};
    c[ImGuiCol_HeaderActive] = {0.20f, 0.34f, 0.40f, 1};
    c[ImGuiCol_CheckMark] = spirit;
    c[ImGuiCol_NavCursor] = spirit;
    c[ImGuiCol_TableHeaderBg] = {0.14f, 0.14f, 0.23f, 1};
    c[ImGuiCol_TableRowBgAlt] = {0.80f, 0.63f, 0.90f, 0.045f};
    c[ImGuiCol_ScrollbarGrab] = {0.26f, 0.25f, 0.37f, 1};
    c[ImGuiCol_ScrollbarGrabHovered] = {0.38f, 0.36f, 0.53f, 1};
}

bool primary(const char* text, ImVec2 size = {}, bool arcade = false) {
    ImGui::PushStyleColor(ImGuiCol_Button, arcade ? spirit : ImVec4(0.40f, 0.79f, 0.69f, 1));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, arcade ? ImVec4(0.65f, 0.99f, 1, 1) : aqua);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, arcade ? ImVec4(0.35f, 0.81f, 0.85f, 1) : ImVec4(0.36f, 0.72f, 0.60f, 1));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.035f, 0.095f, 0.105f, 1));
    const bool clicked = ImGui::Button(text, size);
    ImGui::PopStyleColor(4);
    return clicked;
}

void heading(const char* text, float size = 25) {
    ImGui::PushFont(nullptr, size);
    ImGui::TextUnformatted(text);
    ImGui::PopFont();
}

std::string filename(const fs::path& path, const char* fallback) {
    std::error_code error;
    return fs::is_regular_file(path, error) ? utf8(path.filename()) : fallback;
}

class App {
public:
    App() : base(pathFromUtf8(SDL_GetBasePath() ? SDL_GetBasePath() : ".")) {
        settings.read(base / L"settings.ini");
        std::error_code error;
        const auto bundledPatch = base / L"patches" / L"Yu Yu Hakusho Jap-Eng Translation.ips";
        if (settings.patch.empty() && fs::is_regular_file(bundledPatch, error)) settings.patch = bundledPatch;
#ifndef MAKYOU_UI_TEST
        discord.configure(settings.discordApp);
#endif
        const auto database = utf8(base / L"gamecontrollerdb.txt");
        SDL_AddGamepadMappingsFromFile(database.c_str());
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "0");
        if (!SDL_CreateWindowAndRenderer(title, 1140, 800,
                SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY, &launcher, &launcherRenderer))
            throw std::runtime_error(SDL_GetError());
        SDL_SetWindowMinimumSize(launcher, 990, 670);
        if (auto* surface = SDL_LoadBMP(utf8(base / L"assets" / L"wandering-spirit.bmp").c_str())) {
            banner = SDL_CreateTextureFromSurface(launcherRenderer, surface);
            SDL_DestroySurface(surface);
            if (banner) SDL_SetTextureScaleMode(banner, SDL_SCALEMODE_LINEAR);
        }
        initUi(launcher, launcherRenderer);
        pads.update();
    }
    ~App() {
        lobby.leave();
        hostedRelay.tick();
        rollback.reset();
        core.reset();
        backdrop.reset();
        shutdownUi();
        if (gameRenderer) SDL_DestroyRenderer(gameRenderer);
        if (gameWindow) SDL_DestroyWindow(gameWindow);
        if (banner) SDL_DestroyTexture(banner);
        if (previewTexture) SDL_DestroyTexture(previewTexture);
        SDL_DestroyRenderer(launcherRenderer);
        SDL_DestroyWindow(launcher);
        if (localRelay.hProcess) {
            TerminateProcess(localRelay.hProcess, 0);
            CloseHandle(localRelay.hProcess);
        }
    }
    int loop() {
        while (running) {
            hostedRelay.tick();
            lobby.tick();
            if (hostedRelay.running() && !lobby.connected()) hostedRelay.close();
            const auto& room = lobby.view();
            if (core && onlineGame && (!room.active || room.match != launchedMatch)) closeGame(false);
            if (!core && room.active && room.match != launchedMatch) {
                launchedMatch = room.match;
                launch(true);
            }
            processDialog();
            events();
            if (!running) break;
            updateDiscord();
            if (core) gameFrame();
            else {
                updateBackdrop();
                launcherFrame();
            }
            if (pendingClose) { pendingClose = false; closeGame(true); }
            if (pendingLocal) { pendingLocal = false; launch(false); }
            SDL_Delay(3);
        }
        return 0;
    }

#ifdef MAKYOU_UI_TEST
    void verifyDiscordInvite() {
        const auto shared = RoomInvite::make("Relay.Example:27871", "234ABCDZ", true);
        if (!shared) throw std::runtime_error("Could not create a Discord invite.");
        const auto parsed = RoomInvite::parse(shared->chatMessage());
        if (!parsed || parsed->relay != "relay.example:27871" || parsed->code != "234ABCDZ" || !parsed->english)
            throw std::runtime_error("A copied Discord invite lost its connection details.");
        if (RoomInvite::make("127.0.0.1:27860", "234ABCDZ", false) ||
            RoomInvite::parse("MKT1/J/234ABCDZ/relay.example:99999") ||
            RoomInvite::parse("MKT1/E/234ABCDZ/relay.example:27860\nextra"))
            throw std::runtime_error("A malformed or loopback Discord invite was accepted.");
        if (!SDL_getenv("MAKYOU_VERIFY_DISCORD_PIPE")) return;
        if (!DiscordPresence::supported()) throw std::runtime_error("Discord RPC is missing from the portable build.");
        discord.configure("123456789012345678"); // The local test pipe stands in for Discord.
        const auto timeout = Clock::now() + 8s;
        while (Clock::now() < timeout) {
            discord.poll();
            if (discord.ready()) discord.publish(false, true, 2, shared);
            if (auto incoming = discord.takeInvite()) {
                if (incoming->token() != shared->token())
                    throw std::runtime_error("Discord returned a different room.");
                discord.publish(true, true, 2, {});
                SDL_Delay(150);
                discord.configure({});
                std::printf("PASS Discord desktop IPC activity and join callback.\n");
                return;
            }
            SDL_Delay(10);
        }
        throw std::runtime_error("Discord RPC did not return the mock game invite.");
    }
    void smoke(const fs::path& rom, const fs::path& patch, const fs::path& screenshots) {
        verifyDiscordInvite();
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        settings.rom = rom;
        settings.patch = patch;
        settings.english = true;
        settings.profiles.fill(defaultProfile());
        if (!banner) throw std::runtime_error("The launcher banner could not be loaded.");
        for (int i = 0; i < 80 && !waving; ++i) updateBackdrop();
        if (!waving || !backdrop->frameTexture())
            throw std::runtime_error("The launcher could not display the ROM's waving text.");
        for (int i = 0; i < 85; ++i) {
            nextBackdrop = {};
            updateBackdrop();
        }
        const auto waveStart = backdrop->syncChecksum();
        capture = screenshots / L"wave-launcher.bmp";
        launcherFrame();
        for (int i = 0; i < 31; ++i) {
            nextBackdrop = {};
            updateBackdrop();
        }
        if (backdrop->syncChecksum() == waveStart)
            throw std::runtime_error("The wave backdrop stopped advancing.");
        capture = screenshots / L"wave-launcher-next.bmp";
        launcherFrame();
        if (fileBytes(screenshots / L"wave-launcher.bmp", 12 * 1024 * 1024) ==
            fileBytes(screenshots / L"wave-launcher-next.bmp", 12 * 1024 * 1024))
            throw std::runtime_error("Advancing the launcher did not visibly animate the background.");
        page = Page::Palettes;
        for (int fighter = 0; fighter < static_cast<int>(fighters.size()); ++fighter) {
            selectedFighter = fighter;
            for (int i = 0; i < 70 && !spritePreview.ready(fighter) && !spritePreview.unavailable(fighter); ++i)
                updateBackdrop();
            if (!spritePreview.ready(fighter))
                throw std::runtime_error(std::string("Missing Idle, Attack, or Run preview for ") + fighters[fighter].name);
            if (fighter == 3 || fighter == 8 || fighter == 10) {
                for (unsigned pose = 0; pose < previewTabs.size(); ++pose) {
                    selectedPose = pose;
                    paletteDraft.reset();
                    capture = screenshots / fs::path("fighter-" + std::to_string(fighter) + '-' + std::to_string(pose) + ".bmp");
                    launcherFrame();
                }
            }
        }
        selectedFighter = 0;
        selectedPose = 0;
        paletteDraft.reset();
        capture = screenshots / L"palette-editor.bmp";
        launcherFrame();
        if (paletteRom.empty() || !paletteDraft) throw std::runtime_error("The palette editor could not read stock colors.");
        FighterPalette invalid = *paletteDraft;
        invalid[8] = 0;
        if (!paletteIssue(invalid)) throw std::runtime_error("The editor accepted #000000 as a skin shade.");
        invalid.fill(0x038);
        if (!paletteIssue(invalid)) throw std::runtime_error("The editor accepted a solid green palette.");
        const auto original = *paletteDraft;
        selectedCostume = 1;
        selectedPose = 1;
        paletteDraft.reset();
        capture = screenshots / L"palette-attack.bmp";
        launcherFrame();
        if (*paletteDraft == original) throw std::runtime_error("A and B loaded the same stock palette.");
        selectedCostume = 2;
        selectedPose = 2;
        paletteDraft.reset();
        capture = screenshots / L"palette-run.bmp";
        launcherFrame();
        if (*paletteDraft == original) throw std::runtime_error("A and C loaded the same stock palette.");
        const auto before = displayedColors;
        (*paletteDraft)[0] ^= 7;
        launcherFrame();
        if (displayedColors == before) throw std::runtime_error("Changing a shade did not refresh the preview.");
        SDL_SetWindowSize(launcher, 990, 670);
        events();
        capture = screenshots / L"palette-compact.bmp";
        launcherFrame();
        SDL_SetWindowSize(launcher, 1140, 800);
        events();
        page = Page::Online;
        pendingDiscordInvite = RoomInvite::make("relay.example:27871", "234ABCDZ", true);
        capture = screenshots / L"wave-online.bmp";
        launcherFrame();
        pendingDiscordInvite.reset();
        page = Page::Play;
        SDL_SetWindowSize(launcher, 990, 670);
        events();
        capture = screenshots / L"wave-compact.bmp";
        launcherFrame();
        SDL_SetWindowSize(launcher, 1140, 800);
        events();
        std::array<SDL_JoystickID, 4> ids{};
        std::array<std::unique_ptr<SDL_Joystick, decltype(&SDL_CloseJoystick)>, 4> virtualPads{
            std::unique_ptr<SDL_Joystick, decltype(&SDL_CloseJoystick)>(nullptr, SDL_CloseJoystick),
            std::unique_ptr<SDL_Joystick, decltype(&SDL_CloseJoystick)>(nullptr, SDL_CloseJoystick),
            std::unique_ptr<SDL_Joystick, decltype(&SDL_CloseJoystick)>(nullptr, SDL_CloseJoystick),
            std::unique_ptr<SDL_Joystick, decltype(&SDL_CloseJoystick)>(nullptr, SDL_CloseJoystick)};
        for (int i = 0; i < 4; ++i) {
            SDL_VirtualJoystickDesc desc{};
            SDL_INIT_INTERFACE(&desc);
            desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
            desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
            desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
            desc.name = "Virtual test controller";
            ids[i] = SDL_AttachVirtualJoystick(&desc);
            if (!ids[i]) throw std::runtime_error(SDL_GetError());
            virtualPads[i].reset(SDL_OpenJoystick(ids[i]));
        }
        for (int i = 0; i < 4; ++i) {
            pads.testDevice(i, ids[i]);
            if (!pads.get(i) || !SDL_SetJoystickVirtualButton(virtualPads[i].get(), SDL_GAMEPAD_BUTTON_WEST, true))
                throw std::runtime_error("Could not attach all four test controllers.");
        }
        SDL_UpdateJoysticks();
        for (int i = 0; i < 4; ++i) {
            if (pads.input(i, settings.profiles[i], false) != (1u << RETRO_DEVICE_ID_JOYPAD_Y))
                throw std::runtime_error("West failed to map to Mega Drive A on controller " + std::to_string(i + 1) +
                    ". Got mask " + std::to_string(pads.input(i, settings.profiles[i], false)) +
                    ", device " + SDL_GetGamepadName(pads.get(i)) +
                    ", raw " + std::to_string(SDL_GetJoystickButton(virtualPads[i].get(), SDL_GAMEPAD_BUTTON_WEST)) + ".");
        }
        capture = screenshots / L"launcher.bmp";
        events();
        launcherFrame();
        const auto attack = static_cast<size_t>(std::ranges::find(actions, RETRO_DEVICE_ID_JOYPAD_Y, &Action::retro) - actions);
        auto changeButton = [&](int slot, SDL_GamepadButton button, bool down) {
            if (!SDL_SetJoystickVirtualButton(virtualPads[slot].get(), button, down))
                throw std::runtime_error(SDL_GetError());
            SDL_UpdateJoysticks();
            events();
        };
        page = Page::Controls;
        mapping.begin(0, attack, pads.get(0));
        capture = screenshots / L"mapping.bmp";
        launcherFrame();
        changeButton(1, SDL_GAMEPAD_BUTTON_EAST, true);
        if (!mapping.active()) throw std::runtime_error("Mapping accepted a different controller.");
        changeButton(1, SDL_GAMEPAD_BUTTON_EAST, false);
        changeButton(0, SDL_GAMEPAD_BUTTON_EAST, true);
        if (mapping.active() || settings.profiles[0][attack] != SDL_GAMEPAD_BUTTON_EAST)
            throw std::runtime_error("Launcher mapping did not capture East and wait for release.");
        // SDL's ImGui backend normally samples East even with navigation off.
        // Reproduce a sampled press already in the UI queue.
        ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadFaceRight, true);
        launcherFrame();
        if (page != Page::Controls) throw std::runtime_error("The mapped East press acted as Back.");
        changeButton(0, SDL_GAMEPAD_BUTTON_EAST, false);
        ImGui::GetIO().AddKeyEvent(ImGuiKey_GamepadFaceRight, false);
        launcherFrame();
        if (page != Page::Controls || mapping.blocksMenuInput())
            throw std::runtime_error("The launcher did not finish the post-mapping release frame.");
        Settings reloaded;
        reloaded.read(base / L"settings.ini");
        if (reloaded.profiles[0][attack] != SDL_GAMEPAD_BUTTON_EAST)
            throw std::runtime_error("The launcher binding was not saved.");
        SDL_Event key{};
        key.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
        launch(false);
        if (!core || !(SDL_GetWindowFlags(launcher) & SDL_WINDOW_HIDDEN))
            throw std::runtime_error("Game start did not hide the launcher. " + notice);
        gameFrame();
        if (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_NavEnableGamepad)
            throw std::runtime_error("Gameplay erroneously enables ImGui gamepad navigation.");
        for (int i = 0; i < 1260; ++i) core->frame({}, true, false);
        capture = screenshots / L"english-game.bmp";
        gameFrame();
        for (int press = 0; press < 5; ++press) {
            core->frame({1u << RETRO_DEVICE_ID_JOYPAD_START, 0, 0, 0}, true, false);
            for (int i = 0; i < 52; ++i) core->frame({}, true, false);
        }
        for (int i = 0; i < 54; ++i) core->frame({}, true, false);
        core->frame({1u << RETRO_DEVICE_ID_JOYPAD_DOWN, 0, 0, 0}, true, false);
        for (int i = 0; i < 12; ++i) core->frame({}, true, false);
        for (int step = 1; step <= 2; ++step) {
            core->frame({1u << RETRO_DEVICE_ID_JOYPAD_START, 0, 0, 0}, true, false);
            for (int i = 0; i < 80; ++i) core->frame({}, true, false);
            capture = screenshots / (L"practice-" + std::to_wstring(step) + L".bmp");
            nextFrame = Clock::now() + 1s;
            gameFrame();
        }
        for (int press = 0; press < 2; ++press) {
            core->frame({1u << RETRO_DEVICE_ID_JOYPAD_DOWN, 0, 0, 0}, true, false);
            for (int i = 0; i < 12; ++i) core->frame({}, true, false);
        }
        core->frame({1u << RETRO_DEVICE_ID_JOYPAD_START, 0, 0, 0}, true, false);
        for (int i = 0; i < 90; ++i) core->frame({}, true, false);
        Bytes saved(core->stateSize());
        for (int slot = 0; slot < 4; ++slot) {
            if (!core->save(saved.data(), saved.size())) throw std::runtime_error("Could not save the four-player setup.");
            for (int i = 0; i < 24; ++i) core->frame({}, true, false);
            const auto idle = core->syncChecksum();
            if (!core->load(saved.data(), saved.size())) throw std::runtime_error("Could not restore the four-player setup.");
            Buttons input{};
            input[slot] = 1u << RETRO_DEVICE_ID_JOYPAD_B;
            for (int i = 0; i < 24; ++i) core->frame(i < 8 ? input : Buttons{}, true, false);
            if (core->syncChecksum() == idle)
                throw std::runtime_error("The original game ignored player " + std::to_string(slot + 1) + " in four-player mode.");
        }
        capture = screenshots / L"four-player-select.bmp";
        nextFrame = Clock::now() + 1s;
        gameFrame();
        setOverlay(Overlay::Controls);
        mapping.begin(1, attack, pads.get(1));
        SDL_Event escape{};
        escape.type = SDL_EVENT_KEY_DOWN;
        escape.key.windowID = SDL_GetWindowID(gameWindow);
        escape.key.scancode = SDL_SCANCODE_ESCAPE;
        SDL_PushEvent(&escape);
        events();
        if (mapping.active() || overlay != Overlay::Controls || settings.profiles[1][attack] != SDL_GAMEPAD_BUTTON_WEST)
            throw std::runtime_error("Escape did not cancel capture inside the in-game Controls screen.");
        escape.type = SDL_EVENT_KEY_UP;
        SDL_PushEvent(&escape);
        events();
        mapping.begin(1, attack, pads.get(1));
        changeButton(1, SDL_GAMEPAD_BUTTON_RIGHT_STICK, true);
        if (mapping.active() || overlay != Overlay::Controls ||
            pads.input(1, settings.profiles[1], false) != (1u << RETRO_DEVICE_ID_JOYPAD_Y))
            throw std::runtime_error("The in-game binding did not change the gameplay action.");
        changeButton(1, SDL_GAMEPAD_BUTTON_RIGHT_STICK, false);
        capture = screenshots / L"game-controls.bmp";
        gameFrame();
        key.window.windowID = SDL_GetWindowID(gameWindow);
        SDL_PushEvent(&key);
        events();
        if (!pendingClose) throw std::runtime_error("Game close event was ignored.");
        closeGame(true);
        if (core || (SDL_GetWindowFlags(launcher) & SDL_WINDOW_HIDDEN))
            throw std::runtime_error("Launcher did not reopen on game close.");
        settings.english = false;
        launch(false);
        if (!core) throw std::runtime_error("Japanese game did not reopen. " + notice);
        for (int i = 0; i < 1260; ++i) core->frame({}, true, false);
        capture = screenshots / L"japanese-game.bmp";
        gameFrame();
        closeGame(true);
        std::printf("PASS press-to-map in both menus, cancel, selected controller filtering, and binding persistence.\n");
        std::printf("PASS animated backdrop, all 33 fighter poses, button-specific colors, live preview, and palette restrictions.\n");
        std::printf("PASS launcher, language switching, close and return, and four action-mapped virtual controllers.\n");
    }
#endif

private:
    enum class Page { Play, Online, Controls, Palettes };
    enum class Overlay { Closed, Menu, Controls, Chat };

    fs::path base;
    Settings settings;
    Pads pads;
    BindingCapture mapping;
    Lobby lobby;
    DiscordPresence discord;
    std::unique_ptr<Core> core;
    std::unique_ptr<Core> backdrop;
    std::unique_ptr<Rollback> rollback;
    SDL_Window *launcher = nullptr, *gameWindow = nullptr;
    SDL_Renderer *launcherRenderer = nullptr, *gameRenderer = nullptr;
    SDL_Texture* banner = nullptr;
    ImFont* displayFont = nullptr;
    bool running = true, ui = false, pendingClose = false, pendingLocal = false;
    bool onlineGame = false, controllerRelease = true;
    bool mappingEscape = false;
    uint32_t launchedMatch = 0;
    int controller = 0;
    int paletteController = 0, selectedFighter = 0;
    unsigned selectedCostume = 0, selectedPose = 0;
    SpritePreview spritePreview;
    SDL_Texture* previewTexture = nullptr;
    const FighterSprite* displayedSprite = nullptr;
    std::array<uint16_t, 16> displayedColors{};
    std::optional<FighterPalette> paletteDraft;
    Bytes paletteRom;
    std::string paletteFileError;
    bool paletteFileChecked = false, backdropAttempted = false, waving = false;
    unsigned backdropFrames = 0;
    Clock::time_point nextBackdrop{};
    Page page = Page::Play;
    Overlay overlay = Overlay::Closed;
    char invite[512]{}, chat[221]{};
    char discordDraft[21]{};
    std::optional<RoomInvite> pendingDiscordInvite, roomInvite;
    uint32_t lastChat = 0;
    bool focusChat = false;
    std::string notice;
    PROCESS_INFORMATION localRelay{};
    HostedRelay hostedRelay;
    Clock::time_point nextFrame{};
    std::chrono::nanoseconds frameTime{};
#ifdef MAKYOU_UI_TEST
    fs::path capture;
#endif

    struct Dialog {
        std::mutex mutex;
        std::string value;
        bool done = false, patch = false, active = false;
    };
    // SDL can finish a native dialog after its owning window has closed.
    static inline Dialog dialog;

    void initUi(SDL_Window* window, SDL_Renderer* renderer) {
        ImGui::CreateContext();
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.ConfigFlags = ImGuiConfigFlags_NavEnableKeyboard;
        char windows[MAX_PATH]{};
        GetWindowsDirectoryA(windows, MAX_PATH);
        const auto fonts = std::string(windows) + "/Fonts/";
        const auto font = fonts + "segoeui.ttf";
        const bool launcherUi = window == launcher;
        const float fontSize = launcherUi ? 18.0f : 17.0f;
        if (fs::exists(pathFromUtf8(font))) io.FontDefault = io.Fonts->AddFontFromFileTTF(font.c_str(), fontSize);
        ImGui::GetStyle().FontSizeBase = fontSize;
        theme();
        if (launcherUi) {
            launcherTheme();
            const auto display = fonts + "seguibl.ttf";
            if (fs::exists(pathFromUtf8(display))) displayFont = io.Fonts->AddFontFromFileTTF(display.c_str(), 24);
        }
        ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
        ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual);
        ImGui_ImplSDLRenderer3_Init(renderer);
        ui = true;
        controllerRelease = true;
    }
    void shutdownUi() {
        if (!ui) return;
        mapping.cancel();
        mappingEscape = false;
        ImGui_ImplSDLRenderer3_Shutdown();
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
        displayFont = nullptr;
        ui = false;
    }
    void persist() {
        if (!settings.write(base / L"settings.ini"))
            notice = "Could not save settings. Check that the launcher folder is writable.";
    }
    void choose(bool patch) {
        {
            std::lock_guard guard(dialog.mutex);
            if (dialog.active) return;
            dialog.active = true;
            dialog.patch = patch;
        }
        static constexpr SDL_DialogFileFilter romFilters[] = {{"Mega Drive ROM", "md;bin;gen"}, {"All files", "*"}};
        static constexpr SDL_DialogFileFilter ipsFilters[] = {{"IPS translation", "ips"}, {"All files", "*"}};
        SDL_ShowOpenFileDialog([](void*, const char* const* paths, int) {
            std::lock_guard guard(dialog.mutex);
            dialog.value = paths && *paths ? *paths : "";
            dialog.done = true;
        }, nullptr, launcher, patch ? ipsFilters : romFilters, 2, nullptr, false);
    }
    void processDialog() {
        std::lock_guard guard(dialog.mutex);
        if (!dialog.done) return;
        dialog.done = dialog.active = false;
        if (dialog.value.empty()) return;
        const auto path = pathFromUtf8(dialog.value);
        if (dialog.patch) settings.patch = path;
        else {
            settings.rom = path;
            backdrop.reset();
            spritePreview = {};
            displayedSprite = nullptr;
            backdropAttempted = false;
            waving = false;
            backdropFrames = 0;
            paletteFileChecked = false;
            paletteDraft.reset();
        }
        notice.clear();
        persist();
    }
    fs::path library() const { return base / L"genesis_plus_gx_libretro.dll"; }
    bool roomEnglish() const { return roomInvite && lobby.connected() ? roomInvite->english : settings.english; }
    Bytes cartridge() const { return gameBytes(settings.rom, settings.patch, roomEnglish()); }
    void updateBackdrop() {
        if (!backdropAttempted) {
            backdropAttempted = true;
            try {
                // This separate cartridge session exists only while the launcher is open.
                backdrop = std::make_unique<Core>();
                backdrop->open(library(), gameBytes(settings.rom, {}, false), launcherRenderer, false);
            } catch (const std::exception&) {
                backdrop.reset();
            }
        }
        if (!backdrop) return;
        if (!waving) {
            for (int batch = 0; batch < 40 && backdropFrames < 3000; ++batch, ++backdropFrames) {
                const bool skip = backdropFrames > 500 && backdropFrames % 83 < 6;
                backdrop->frame({static_cast<uint16_t>(skip ? 1u << RETRO_DEVICE_ID_JOYPAD_START : 0), 0, 0, 0},
                    false, false);
                if (backdrop->menuWave()) {
                    spritePreview.start(*backdrop);
                    backdrop->isolateBackdrop(true);
                    waving = true;
                    nextBackdrop = Clock::now();
                    break;
                }
            }
            if (!waving && backdropFrames >= 3000) backdrop.reset();
            if (!waving) return;
        }
        if (const auto now = Clock::now(); now >= nextBackdrop) {
            backdrop->frame({}, true, false);
            nextBackdrop = now + 16ms;
        }
        if (page == Page::Palettes) spritePreview.update(*backdrop, selectedFighter);
    }
    void startLocalRelay() {
        if (std::strcmp(settings.relay, "127.0.0.1") != 0 && std::strcmp(settings.relay, "localhost") != 0) return;
        if (localRelay.hProcess) {
            if (WaitForSingleObject(localRelay.hProcess, 0) == WAIT_TIMEOUT) return;
            CloseHandle(localRelay.hProcess);
            localRelay = {};
        }
        const auto executable = base / L"Makyou Relay.exe";
        std::wstring command = L"\"" + executable.native() + L"\" --local";
        STARTUPINFOW startup{};
        startup.cb = sizeof startup;
        if (CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
            nullptr, base.c_str(), &startup, &localRelay)) {
            CloseHandle(localRelay.hThread);
            localRelay.hThread = nullptr;
        }
    }
    int roomPlayers() const {
        return static_cast<int>(std::ranges::count_if(lobby.view().players, [](const Member& member) {
            return !member.name.empty();
        }));
    }
    std::optional<RoomInvite> shareRoom() const {
        const auto& room = lobby.view();
        if (room.self < 0 || room.active || room.starting || core || roomPlayers() >= 4) return std::nullopt;
        if (roomInvite) return roomInvite;
        if (hostedRelay.running()) return hostedRelay.invite(room.code, roomEnglish());
        return RoomInvite::make(settings.relay, room.code, roomEnglish());
    }
    void updateDiscord() {
        if (discord.ready()) {
            const auto& room = lobby.view();
            discord.publish(core != nullptr || room.active || room.starting, room.self >= 0,
                roomPlayers(), shareRoom());
        }
        discord.poll();
        if (auto received = discord.takeInvite()) {
            pendingDiscordInvite = std::move(*received);
            if (!core) page = Page::Online;
        }
    }
    bool connect(bool host, const RoomInvite* destination = nullptr) {
        notice.clear();
        try {
            std::optional<RoomInvite> entered;
            if (!host && !destination) {
                entered = RoomInvite::parse(invite);
                if (entered) destination = &*entered;
            }
            std::string code;
            if (destination) code = destination->code;
            else if (!host) {
                if (!settings.customRelay)
                    throw std::runtime_error("Paste the full room code copied by the host.");
                for (unsigned char c : std::string(invite)) {
                    if (c == ' ' || c == '-') continue;
                    code.push_back(static_cast<char>(SDL_toupper(c)));
                }
                if (code.size() != 8) throw std::runtime_error("Paste the full room code or enter the server's eight-character code.");
            }
            const bool english = destination ? destination->english : settings.english;
            auto version = sha256(gameBytes(settings.rom, settings.patch, english)) +
                sha256(fileBytes(library(), 40 * 1024 * 1024));
            auto fingerprint = sha256(Bytes(version.begin(), version.end()));
            launchedMatch = 0;
            chat[0] = 0;
            lastChat = 0;
            if (destination) lobby.connect(*destination, settings.name, fingerprint, settings.palettes[0]);
            else if (host && !settings.customRelay) {
                const auto port = hostedRelay.open();
                lobby.connect("127.0.0.1:" + std::to_string(port), settings.name, {}, fingerprint, settings.palettes[0]);
            } else {
                if (host) startLocalRelay();
                lobby.connect(settings.relay, settings.name, code, fingerprint, settings.palettes[0]);
            }
            roomInvite = destination ? std::optional(*destination) : std::nullopt;
            persist();
            return true;
        } catch (const std::exception& error) {
            notice = error.what();
            return false;
        }
    }
    void launch(bool online) {
        notice.clear();
        try {
            backdrop.reset();
            spritePreview.resetSession();
            displayedSprite = nullptr;
            backdropAttempted = false;
            waving = false;
            backdropFrames = 0;
            auto bytes = cartridge();
            if (!SDL_CreateWindowAndRenderer("Yu Yu Hakusho - Makyou Toitsusen", 960, 720,
                SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN, &gameWindow, &gameRenderer))
                throw std::runtime_error(SDL_GetError());
            SDL_SetWindowMinimumSize(gameWindow, 620, 520);
            core = std::make_unique<Core>();
            core->open(library(), std::move(bytes), gameRenderer, true);
            if (online) {
                MatchPalettes matchColors{};
                for (size_t slot = 0; slot < matchColors.size(); ++slot)
                    matchColors[slot] = lobby.view().players[slot].palettes;
                core->setPalettes(matchColors);
            } else {
                core->setPalettes(settings.palettes);
            }
            if (online) rollback = std::make_unique<Rollback>(*core, lobby);
            onlineGame = online;
            frameTime = std::chrono::nanoseconds(static_cast<int64_t>(1e9 / core->av.timing.fps));
            nextFrame = Clock::now();
            overlay = Overlay::Closed;
            shutdownUi();
            SDL_HideWindow(launcher);
            initUi(gameWindow, gameRenderer);
            SDL_ShowWindow(gameWindow);
            SDL_RaiseWindow(gameWindow);
        } catch (const std::exception& error) {
            const std::string reason = error.what();
            if (online) lobby.end();
            closeGame(false);
            notice = reason;
        }
    }
    void closeGame(bool notify) {
        if (onlineGame && notify) lobby.end();
        rollback.reset();
        core.reset();
        if (gameWindow) {
            shutdownUi();
            SDL_DestroyRenderer(gameRenderer);
            SDL_DestroyWindow(gameWindow);
            gameRenderer = nullptr;
            gameWindow = nullptr;
        }
        if (!ui) initUi(launcher, launcherRenderer);
        SDL_ShowWindow(launcher);
        SDL_RaiseWindow(launcher);
        if (onlineGame) page = Page::Online;
        onlineGame = false;
    }
    void setOverlay(Overlay value) {
        if (overlay == value) return;
        mapping.cancel();
        overlay = value;
        controllerRelease = true;
        ImGui::GetIO().ClearInputKeys();
        if (value == Overlay::Chat) focusChat = true;
        if (core && !onlineGame && value != Overlay::Closed) core->clearAudio();
    }
    void events() {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            auto* active = core ? gameWindow : launcher;
            const auto window = SDL_GetWindowID(active);
            if (event.type == SDL_EVENT_QUIT) {
                if (core) pendingClose = true;
                else running = false;
            }
            if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == window) {
                if (core) pendingClose = true;
                else running = false;
            }
            if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST && event.window.windowID == window) {
                mapping.cancel();
                mappingEscape = false;
            }
            if (event.type == SDL_EVENT_GAMEPAD_REMOVED) mapping.disconnected(event.gdevice.which);
            if (event.type == SDL_EVENT_GAMEPAD_ADDED || event.type == SDL_EVENT_GAMEPAD_REMOVED) pads.update();
            if (mapping.active() && event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
                if (mapping.applyButton(event.gbutton, settings.profiles)) {
                    controllerRelease = true;
                    persist();
                }
                continue;
            }
            if ((event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) &&
                event.key.windowID == window && event.key.scancode == SDL_SCANCODE_ESCAPE) {
                if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && mapping.active()) {
                    controllerRelease = true;
                    mapping.cancel();
                    mappingEscape = true;
                }
                if (mappingEscape) {
                    mappingEscape = event.type != SDL_EVENT_KEY_UP;
                    continue;
                }
            }
            if (core && event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && event.key.windowID == window) {
                if (event.key.scancode == SDL_SCANCODE_F1) {
                    setOverlay(overlay == Overlay::Controls ? Overlay::Closed : Overlay::Controls);
                    continue;
                }
                if (event.key.scancode == SDL_SCANCODE_F2 && onlineGame) {
                    setOverlay(overlay == Overlay::Chat ? Overlay::Closed : Overlay::Chat);
                    continue;
                }
                if (event.key.scancode == SDL_SCANCODE_ESCAPE && !ImGui::GetIO().WantTextInput &&
                    !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
                    setOverlay(overlay == Overlay::Closed ? Overlay::Menu : Overlay::Closed);
                    continue;
                }
            }
            if (core && event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && event.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE) {
                setOverlay(overlay == Overlay::Closed ? Overlay::Menu : Overlay::Closed);
                continue;
            }
            ImGui_ImplSDL3_ProcessEvent(&event);
        }
    }
    void begin(SDL_Window* window, bool menu) {
        auto& io = ImGui::GetIO();
        const bool focused = SDL_GetKeyboardFocus() == window;
        const bool mappingOwnsInput = mapping.blocksMenuInput();
        if (menu && focused && controllerRelease) {
            controllerRelease = false;
            for (int i = 0; i < 4; ++i) {
                auto* pad = pads.get(i);
                if (pad && (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH) ||
                            SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_EAST))) controllerRelease = true;
            }
        }
        const bool enabled = menu && focused && !controllerRelease && !mappingOwnsInput;
        if (enabled != ((io.ConfigFlags & ImGuiConfigFlags_NavEnableGamepad) != 0)) {
            ImGui_ImplSDL3_SetGamepadMode(enabled ? ImGui_ImplSDL3_GamepadMode_AutoFirst :
                ImGui_ImplSDL3_GamepadMode_Manual);
            if (enabled) io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
            else io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
            for (int key = ImGuiKey_GamepadStart; key <= ImGuiKey_GamepadRStickDown; ++key)
                io.AddKeyEvent(static_cast<ImGuiKey>(key), false);
        }
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
    }
    bool gamepadBackPressed() const {
        return (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_NavEnableGamepad) &&
            ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
    }
    void draw(SDL_Renderer* renderer) {
        ImGui::Render();
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
#ifdef MAKYOU_UI_TEST
        if (!capture.empty()) {
            auto* surface = SDL_RenderReadPixels(renderer, nullptr);
            if (!surface || !SDL_SaveBMP(surface, utf8(capture).c_str())) {
                SDL_DestroySurface(surface);
                throw std::runtime_error(SDL_GetError());
            }
            SDL_DestroySurface(surface);
            capture.clear();
        }
#endif
        SDL_RenderPresent(renderer);
    }
    static constexpr auto card = ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding |
        ImGuiChildFlags_NavFlattened;

    void drawWave(ImDrawList* list, ImVec2 low, ImVec2 high, float tileHeight, int opacity) const {
        if (!waving || !backdrop || !backdrop->frameTexture()) return;
        const auto image = reinterpret_cast<ImTextureID>(backdrop->frameTexture());
        const float tileWidth = tileHeight * 320.0f / 224.0f;
        const auto tint = IM_COL32(170, 199, 255, opacity);
        for (float y = low.y; y < high.y; y += tileHeight) {
            for (float x = low.x; x < high.x; x += tileWidth) {
                const float right = std::min(x + tileWidth, high.x);
                const float bottom = std::min(y + tileHeight, high.y);
                list->AddImage(image, {x, y}, {right, bottom}, {0, 0},
                    {(right - x) / tileWidth, (bottom - y) / tileHeight}, tint);
            }
        }
    }

    void displayHeading(const char* text, float size) const {
        ImGui::PushFont(displayFont, size);
        ImGui::TextUnformatted(text);
        ImGui::PopFont();
    }
    void playHero() {
        const float height = std::clamp(ImGui::GetWindowHeight() - 369.0f, 220.0f, 308.0f);
        const float copyY = (height - 228.0f) * 0.48f;
        ImGui::BeginChild("Cartridge banner", {0, height}, card,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        const auto origin = ImGui::GetWindowPos();
        const auto size = ImGui::GetWindowSize();
        const ImVec2 low{origin.x + 1, origin.y + 1};
        const ImVec2 high{origin.x + size.x - 1, origin.y + size.y - 1};
        auto* drawList = ImGui::GetWindowDrawList();
        if (waving && backdrop && backdrop->frameTexture()) {
            drawList->AddRectFilled(low, high, IM_COL32(11, 12, 37, 255));
            drawWave(drawList, low, high, 215.0f, 193);
            drawList->AddRectFilledMultiColor(low, {low.x + size.x * 0.68f, high.y},
                IM_COL32(11, 12, 30, 240), IM_COL32(11, 12, 30, 0),
                IM_COL32(11, 12, 30, 0), IM_COL32(11, 12, 30, 240));
        } else if (banner) {
            float sourceWidth = 0, sourceHeight = 0;
            SDL_GetTextureSize(banner, &sourceWidth, &sourceHeight);
            const float visible = std::min(1.0f, size.y * sourceWidth / (size.x * sourceHeight));
            const float top = (1.0f - visible) * 0.16f;
            drawList->AddImage(reinterpret_cast<ImTextureID>(banner), low, high, {0, top}, {1, top + visible});
        } else {
            drawList->AddRectFilledMultiColor({low.x + 8, low.y + 8}, {high.x - 8, high.y - 8},
                IM_COL32(26, 21, 44, 255), IM_COL32(26, 64, 89, 255),
                IM_COL32(28, 35, 67, 255), IM_COL32(17, 16, 31, 255));
        }
        const float accentY = origin.y + 40 + copyY;
        drawList->AddRectFilled({origin.x + 32, accentY}, {origin.x + 69, accentY + 3},
            ImGui::GetColorU32(spirit), 2);
        ImGui::SetCursorPos({32, 54 + copyY});
        displayHeading("YU YU HAKUSHO", size.x < 1000.0f ? 46.0f : 52.0f);
        ImGui::SetCursorPos({33, 114 + copyY});
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.82f, 0.82f, 0.94f, 1));
        heading("Makyou Toitsusen", 23);
        ImGui::PopStyleColor();
        ImGui::SetCursorPos({32, 149 + copyY});
        if (primary("Play locally", {164, 47}, true)) pendingLocal = true;
        ImGui::SameLine();
        if (ImGui::Button("Go online", {134, 47})) page = Page::Online;
        ImGui::EndChild();
    }
    void cartridgeRow(const char* label, const fs::path& path, const char* empty, bool patch) {
        const float buttonWidth = 113;
        const auto padding = ImGui::GetStyle().WindowPadding.x;
        const float buttonX = ImGui::GetWindowWidth() - padding - buttonWidth;
        ImGui::BeginGroup();
        ImGui::TextUnformatted(label);
        ImGui::PushTextWrapPos(buttonX - 12);
        ImGui::TextDisabled("%s", filename(path, empty).c_str());
        ImGui::PopTextWrapPos();
        if (!path.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
            ImGui::SetTooltip("%s", utf8(path).c_str());
        ImGui::EndGroup();
        ImGui::SameLine(buttonX);
        if (ImGui::Button(patch ? "Choose IPS" : "Choose ROM", {buttonWidth, 39})) choose(patch);
    }
    void files() {
        playHero();
        ImGui::Dummy({0, 4});
        const float available = ImGui::GetContentRegionAvail().x;
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        const float height = std::max(296.0f, ImGui::GetContentRegionAvail().y - 3.0f);
        ImGui::BeginChild("Cartridge", {std::floor((available - gap) * 0.54f), height}, card);
        displayHeading("Game files", 24);
        ImGui::Dummy({0, 1});
        cartridgeRow("Japanese ROM", settings.rom, "Select your original cartridge file.", false);
        ImGui::Separator();
        cartridgeRow("English translation", settings.patch, "Select an IPS patch to play in English.", true);
        ImGui::Separator();
        ImGui::TextUnformatted("Game language");
        const char* languages[] = {"Japanese", "English"};
        for (int i = 0; i < 2; ++i) {
            if (i) ImGui::SameLine();
            const bool selected = settings.english == (i == 1);
            if (selected) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_Header));
                ImGui::PushStyleColor(ImGuiCol_Text, spirit);
            }
            const bool clicked = ImGui::Button(languages[i], {112, 37});
            if (selected) ImGui::PopStyleColor(2);
            if (clicked && !selected) {
                settings.english = i == 1;
                persist();
            }
        }
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("Player connections", {0, height}, card);
        displayHeading("Local controllers", 24);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(13, 9));
        if (ImGui::BeginTable("Local slots", 2, ImGuiTableFlags_SizingStretchSame)) {
            for (int i = 0; i < 4; ++i) {
                ImGui::TableNextColumn();
                ImGui::BeginChild(static_cast<ImGuiID>(100 + i), {0, 74}, card,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
                auto* pad = pads.get(i);
                ImGui::TextColored(pad || i == 0 ? violet : ImGui::GetStyleColorVec4(ImGuiCol_Text),
                    "Player %d", i + 1);
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                ImGui::TextWrapped("%s", pad ? SDL_GetGamepadName(pad) : (i ? "Awaiting controller" : "Keyboard ready"));
                ImGui::PopStyleColor();
                ImGui::EndChild();
            }
            ImGui::EndTable();
        }
        ImGui::PopStyleVar();
        if (ImGui::Button("Edit controls", {143, 38})) page = Page::Controls;
        ImGui::EndChild();
    }
    static ImVec4 displayColor(uint16_t color) {
        const auto [r, g, b] = paletteChannels(color);
        return {r / 7.0f, g / 7.0f, b / 7.0f, 1};
    }
    void sendPaletteChanges() {
        persist();
        if (paletteController == 0) lobby.setPalettes(settings.palettes[0]);
    }
    static std::string paletteBindingName(int button) {
        switch (button) {
        case SDL_GAMEPAD_BUTTON_SOUTH: return "Xbox A / PS Cross";
        case SDL_GAMEPAD_BUTTON_EAST: return "Xbox B / PS Circle";
        case SDL_GAMEPAD_BUTTON_WEST: return "Xbox X / PS Square";
        case SDL_GAMEPAD_BUTTON_NORTH: return "Xbox Y / PS Triangle";
        default: return bindingName(button);
        }
    }
    void showSpritePreview(const FighterPalette& draft) {
        displayHeading("Sprite preview", 23);
        const float buttonWidth = (ImGui::GetContentRegionAvail().x - 2 * ImGui::GetStyle().ItemSpacing.x) / 3;
        for (unsigned pose = 0; pose < previewTabs.size(); ++pose) {
            if (pose) ImGui::SameLine();
            if (ImGui::Selectable(previewTabs[pose], selectedPose == pose, 0, {buttonWidth, 24})) selectedPose = pose;
        }
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 size{ImGui::GetContentRegionAvail().x, 270};
        const ImVec2 end{origin.x + size.x, origin.y + size.y};
        auto* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(origin, end, IM_COL32(26, 29, 46, 255), 8);
        const float floor = end.y - 29;
        draw->AddLine({origin.x + 18, floor}, {end.x - 18, floor}, IM_COL32(91, 112, 143, 135));
        draw->AddRect(origin, end, IM_COL32(95, 105, 146, 135), 8);

        const auto& sprite = spritePreview.sprite(selectedFighter, selectedPose);
        if (!sprite.pixels.empty()) {
            auto colors = stockSpriteColors(paletteRom, selectedFighter, selectedCostume);
            std::ranges::copy(draft, colors.begin() + 6);
            if (displayedSprite != &sprite || displayedColors != colors || !previewTexture) {
                if (previewTexture) SDL_DestroyTexture(previewTexture);
                previewTexture = SDL_CreateTexture(launcherRenderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC,
                    static_cast<int>(sprite.width), static_cast<int>(sprite.height));
                if (previewTexture) {
                    std::array<std::array<uint8_t, 4>, 16> rgba{};
                    for (size_t i = 1; i < rgba.size(); ++i) {
                        const auto [r, g, b] = paletteChannels(colors[i]);
                        rgba[i] = {static_cast<uint8_t>(r * 255 / 7), static_cast<uint8_t>(g * 255 / 7),
                                   static_cast<uint8_t>(b * 255 / 7), 255};
                    }
                    std::vector<std::array<uint8_t, 4>> pixels(sprite.pixels.size());
                    std::ranges::transform(sprite.pixels, pixels.begin(), [&](uint8_t index) { return rgba[index]; });
                    SDL_UpdateTexture(previewTexture, nullptr, pixels.data(), static_cast<int>(sprite.width * 4));
                    SDL_SetTextureBlendMode(previewTexture, SDL_BLENDMODE_BLEND);
                    SDL_SetTextureScaleMode(previewTexture, SDL_SCALEMODE_NEAREST);
                }
                displayedColors = colors;
                displayedSprite = &sprite;
            }
            if (previewTexture) {
                // The same Mega Drive pixel uses the same display scale in
                // every pose, including wide attacks and tall fighters.
                const float scale = std::min(2.0f, (size.x - 18) / 120.0f);
                const float width = sprite.width * scale, height = sprite.height * scale;
                const float x = std::floor(origin.x + (size.x - width) * 0.5f);
                draw->AddImage(reinterpret_cast<ImTextureID>(previewTexture), {x, floor - height}, {x + width, floor});
            }
        } else {
            const char* status = spritePreview.unavailable(selectedFighter) || (backdropAttempted && !backdrop)
                ? "Preview unavailable" : "Loading fighter sprite...";
            const float width = ImGui::CalcTextSize(status).x;
            draw->AddText({origin.x + (size.x - width) * 0.5f, origin.y + size.y * 0.45f},
                ImGui::GetColorU32(ImGuiCol_TextDisabled), status);
        }
        ImGui::Dummy(size);
        ImGui::TextDisabled("%s palette", costumeButtons[selectedCostume]);
    }
    void editPalettes() {
        if (!paletteFileChecked) {
            paletteFileChecked = true;
            paletteRom.clear();
            paletteFileError.clear();
            try {
                paletteRom = gameBytes(settings.rom, {}, false);
            } catch (const std::exception&) {
                paletteFileError = "Choose the original Japanese ROM in Local play to load the fighter colors.";
            }
        }
        displayHeading("Fighter palettes", 33);
        ImGui::TextDisabled("Online rooms share the custom colors saved under Controller 1.");
        ImGui::Dummy({0, 5});
        if (paletteRom.empty()) {
            ImGui::TextWrapped("%s", paletteFileError.c_str());
            if (ImGui::Button("Choose ROM")) choose(false);
            return;
        }
        const float height = std::min(552.0f, ImGui::GetContentRegionAvail().y - 2);
        ImGui::BeginChild("Fighter roster", {170, height}, card);
        displayHeading("Fighter", 23);
        for (int i = 0; i < static_cast<int>(fighters.size()); ++i) {
            if (ImGui::Selectable(fighters[i].name, selectedFighter == i)) {
                selectedFighter = i;
                paletteDraft.reset();
            }
        }
        ImGui::EndChild();
        ImGui::SameLine();
        const float previewWidth = std::clamp(ImGui::GetContentRegionAvail().x * 0.34f, 225.0f, 310.0f);
        ImGui::BeginChild("Palette editor", {-previewWidth - ImGui::GetStyle().ItemSpacing.x, height}, card);
        const bool compact = height < 520;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {8, compact ? 4.0f : 6.0f});
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {9, compact ? 3.0f : 4.0f});
        if (compact) ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, {8, 1});
        displayHeading(fighters[selectedFighter].name, 25);
        for (int slot = 0; slot < 4; ++slot) {
            if (slot) ImGui::SameLine();
            char label[22];
            SDL_snprintf(label, sizeof label, "Controller %d", slot + 1);
            const float slotWidth = (ImGui::GetWindowWidth() - 2 * ImGui::GetStyle().WindowPadding.x - 24) / 4;
            if (ImGui::Selectable(label, paletteController == slot, 0, {slotWidth, 22})) {
                paletteController = slot;
                paletteDraft.reset();
            }
        }

        ImGui::TextUnformatted("Character select button");
        for (unsigned variant = 0; variant < costumeButtons.size(); ++variant) {
            if (variant) ImGui::SameLine();
            if (ImGui::Selectable(costumeButtons[variant], selectedCostume == variant, 0, {75, 22})) {
                selectedCostume = variant;
                paletteDraft.reset();
            }
        }
        constexpr int confirms[]{RETRO_DEVICE_ID_JOYPAD_Y, RETRO_DEVICE_ID_JOYPAD_B, RETRO_DEVICE_ID_JOYPAD_A};
        const auto action = std::ranges::find(actions, confirms[selectedCostume], &Action::retro);
        const auto& profile = settings.profiles[paletteController];
        const auto physical = paletteBindingName(profile[action - actions]);
        ImGui::TextDisabled("%s", physical.c_str());
        if (paletteController == 0) {
            ImGui::SameLine();
            ImGui::TextDisabled("/ Keyboard %s", SDL_GetScancodeName(action->key));
        }
        if (selectedCostume == 0) {
            const auto start = std::ranges::find(actions, RETRO_DEVICE_ID_JOYPAD_START, &Action::retro);
            ImGui::TextDisabled("Start also selects this palette (%s).", bindingName(profile[start - actions]).c_str());
        }
        auto& saved = settings.palettes[paletteController][selectedFighter][selectedCostume];
        const auto stock = stockPalette(paletteRom, selectedFighter, selectedCostume);
        const auto reference = usesStock(saved) ? stock : saved;
        if (!paletteDraft) paletteDraft = reference;
        auto& draft = *paletteDraft;
        ImGui::Spacing();
        ImGui::TextUnformatted("Costume and details");
        if (ImGui::BeginTable("Costume shades", ImGui::GetContentRegionAvail().x >= 410 ? 4 : 2,
                              ImGuiTableFlags_SizingStretchSame)) {
            for (int i = 0; i < 8; ++i) {
                ImGui::TableNextColumn();
                ImGui::PushID(i);
                const auto label = "Shade " + std::to_string(i + 1);
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(label.c_str());
                pickColor("##Shade", draft[i]);
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::Spacing();
        ImGui::TextUnformatted("Skin");
        if (ImGui::BeginTable("Skin shades", 2, ImGuiTableFlags_SizingStretchSame)) {
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Shadow");
            pickColor("##SkinShadow", draft[8]);
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Highlight");
            pickColor("##SkinHighlight", draft[9]);
            ImGui::EndTable();
        }
        ImGui::Spacing();
        const bool changed = draft != reference;
        const char* issue = changed ? paletteIssue(draft) : nullptr;
        if (issue) {
            ImGui::PushTextWrapPos();
            ImGui::TextColored(amber, "%s", issue);
            ImGui::PopTextWrapPos();
        }
        else if (changed) ImGui::TextColored(spirit, "Ready to apply.");
        else ImGui::TextDisabled("%s", usesStock(saved) ? "Using stock colors." : "Using custom colors.");
        ImGui::BeginDisabled(!changed || issue != nullptr);
        if (primary("Apply palette", {142, compact ? 32.0f : 38.0f}, true)) {
            saved = draft;
            sendPaletteChanges();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Restore stock", {139, compact ? 32.0f : 38.0f})) {
            draft = stock;
            saved = {};
            sendPaletteChanges();
        }
        ImGui::PopStyleVar(compact ? 3 : 2);
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("Fighter preview", {0, height}, card);
        showSpritePreview(draft);
        ImGui::EndChild();
    }
    void pickColor(const char* label, uint16_t& packed) {
        const auto preview = displayColor(packed);
        float rgb[] = {preview.x, preview.y, preview.z};
        ImGui::SetNextItemWidth(-1);
        if (ImGui::ColorEdit3(label, rgb, ImGuiColorEditFlags_DisplayHex | ImGuiColorEditFlags_NoOptions)) {
            const auto channel = [](float value) {
                return static_cast<unsigned>(std::round(std::clamp(value, 0.0f, 1.0f) * 7));
            };
            packed = static_cast<uint16_t>(channel(rgb[0]) | (channel(rgb[1]) << 3) | (channel(rgb[2]) << 6));
        }
    }
    void chatPanel(float height) {
        const auto& lines = lobby.view().chat;
        ImGui::BeginChild("Conversation", {0, height}, ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
        if (lines.empty()) ImGui::TextDisabled("No messages yet.");
        for (const auto& line : lines) {
            ImGui::TextColored(core ? aqua : violet, "%s", line.from.c_str());
            ImGui::SameLine();
            ImGui::TextWrapped("%s", line.text.c_str());
        }
        if (!lines.empty() && lines.back().number != lastChat &&
            ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 35) ImGui::SetScrollHereY(1);
        if (!lines.empty()) lastChat = lines.back().number;
        ImGui::EndChild();
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 88);
        if (focusChat) { ImGui::SetKeyboardFocusHere(); focusChat = false; }
        const bool enter = ImGui::InputTextWithHint("##Message", "Write a message", chat, sizeof chat,
            ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if ((ImGui::Button("Send", {78, 0}) || enter) && chat[0]) {
            lobby.say(chat);
            chat[0] = 0;
            focusChat = enter;
        }
    }
    void pasteDiscordInvite() {
        char* text = SDL_GetClipboardText();
        const auto incoming = text ? RoomInvite::parse(text) : std::nullopt;
        SDL_free(text);
        if (incoming) {
            pendingDiscordInvite = incoming;
            notice.clear();
        } else notice = "Copy a Makyou Discord invite, then use Paste Discord invite.";
    }
    void discordSettings() {
        if (!DiscordPresence::supported()) return;
        if (ImGui::Button("Discord settings")) {
            SDL_strlcpy(discordDraft, settings.discordApp, sizeof discordDraft);
            ImGui::OpenPopup("Discord settings");
        }
        if (!ImGui::BeginPopup("Discord settings")) return;
        ImGui::TextUnformatted("Discord Rich Presence");
        ImGui::TextUnformatted("Application ID");
        ImGui::SetNextItemWidth(245);
        ImGui::InputText("##DiscordApp", discordDraft, sizeof discordDraft, ImGuiInputTextFlags_CharsDecimal);
        ImGui::TextDisabled("Use the same ID as the other players. Clear it to turn this off.");
        const bool valid = !discordDraft[0] || DiscordPresence::validApplicationId(discordDraft);
        ImGui::BeginDisabled(!valid);
        if (ImGui::Button("Save Discord settings")) {
            SDL_strlcpy(settings.discordApp, discordDraft, sizeof settings.discordApp);
            discord.configure(settings.discordApp);
            persist();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    }
    void shareDiscordInvite() {
        const auto inviteToCopy = shareRoom();
        ImGui::BeginDisabled(!inviteToCopy);
        if (ImGui::Button("Invite via Discord")) ImGui::OpenPopup("Discord invite");
        ImGui::EndDisabled();
        if (!inviteToCopy && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            const auto& room = lobby.view();
            ImGui::SetTooltip("%s", room.starting || room.active || roomPlayers() >= 4
                ? "Discord invites are available while the room has open seats."
                : hostedRelay.discovering() ? "Preparing your room code..." : "This room has no shareable code yet.");
        }
        if (!ImGui::BeginPopup("Discord invite")) return;
        if (inviteToCopy) {
            ImGui::TextUnformatted("Share this room in a Discord message");
            if (ImGui::Button("Copy Discord invite")) {
                if (SDL_SetClipboardText(inviteToCopy->chatMessage().c_str())) {
                    notice = "Discord invite copied. Paste it into a DM or channel.";
                    ImGui::CloseCurrentPopup();
                } else notice = "Could not copy the Discord invite.";
            }
            ImGui::Separator();
            const auto status = discord.status();
            ImGui::TextDisabled("%.*s", static_cast<int>(status.size()), status.data());
            if (discord.ready())
                ImGui::TextDisabled("Use Discord's game invite option to send a native invite.");
            else discordSettings();
        } else ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    void reviewDiscordInvite(bool busy) {
        if (!pendingDiscordInvite) return;
        const auto& incoming = *pendingDiscordInvite;
        ImGui::BeginChild("Discord room invitation", {0, 104}, card);
        ImGui::TextColored(violet, "Discord invite  %s  /  %s", incoming.code.c_str(), incoming.english ? "English" : "Japanese");
        ImGui::BeginDisabled(busy);
        if (ImGui::Button("Join invited room") && connect(false, &incoming)) pendingDiscordInvite.reset();
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Dismiss invite")) pendingDiscordInvite.reset();
        ImGui::EndChild();
    }
    void online() {
        const auto& room = lobby.view();
        if (room.self < 0) {
            displayHeading("Online rooms", 36);
            ImGui::TextDisabled("Private rooms for up to four players.");
            ImGui::Dummy({0, 12});
            const bool busy = lobby.connected();
            reviewDiscordInvite(busy);
            const float available = ImGui::GetContentRegionAvail().x;
            const float gap = ImGui::GetStyle().ItemSpacing.x;
            ImGui::BeginChild("Connection", {std::floor((available - gap) * 0.49f), 336}, card);
            displayHeading("Connection", 24);
            ImGui::Dummy({0, 5});
            ImGui::BeginDisabled(busy);
            ImGui::TextUnformatted("Username");
            ImGui::SetNextItemWidth(-1);
            ImGui::InputText("##Username", settings.name, sizeof settings.name);
            if (ImGui::IsItemDeactivatedAfterEdit()) persist();
            if (ImGui::CollapsingHeader("Advanced connection settings")) {
                if (ImGui::Checkbox("Use custom lobby server", &settings.customRelay)) persist();
                if (settings.customRelay) {
                    ImGui::TextUnformatted("Lobby server");
                    ImGui::SetNextItemWidth(-1);
                    ImGui::InputText("##LobbyServer", settings.relay, sizeof settings.relay);
                    if (ImGui::IsItemDeactivatedAfterEdit()) persist();
                }
            }
            ImGui::EndDisabled();
            ImGui::TextColored(violet, "Game language  %s", settings.english ? "English" : "Japanese");
            discordSettings();
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginChild("Room actions", {0, 336}, card);
            displayHeading("Host or join", 24);
            ImGui::Dummy({0, 8});
            ImGui::BeginDisabled(busy);
            if (primary("Host a room", {155, 44}, true)) connect(true);
            ImGui::TextDisabled("Copy your room code and share it with friends.");
            ImGui::Dummy({0, 4});
            ImGui::Separator();
            ImGui::TextUnformatted("Room code");
            ImGui::SetNextItemWidth(std::max(128.0f, ImGui::GetContentRegionAvail().x - 133.0f));
            const bool enter = ImGui::InputTextWithHint("##RoomCode", "Paste the host's room code", invite, sizeof invite,
                ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine();
            if (ImGui::Button("Join room", {121, 0}) || enter) connect(false);
            if (ImGui::Button("Paste Discord invite")) pasteDiscordInvite();
            ImGui::EndDisabled();
            if (busy && ImGui::Button("Cancel connection")) lobby.leave();
            ImGui::EndChild();
            return;
        }
        const auto shared = shareRoom();
        const bool localTesting = !hostedRelay.running() && !roomInvite && settings.customRelay &&
            (std::strcmp(settings.relay, "127.0.0.1") == 0 || std::strcmp(settings.relay, "localhost") == 0);
        displayHeading("Online room", 32);
        ImGui::SameLine();
        ImGui::BeginDisabled(!shared && !localTesting);
        if (ImGui::Button("Copy room code")) {
            const auto code = shared ? shared->token() : room.code;
            notice = SDL_SetClipboardText(code.c_str()) ? "Room code copied." : "Could not copy the room code.";
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        shareDiscordInvite();
        ImGui::SameLine();
        if (ImGui::Button("Leave room")) {
            lobby.leave();
            lastChat = 0;
            return;
        }
        if (hostedRelay.discovering()) ImGui::TextDisabled("Preparing your room code...");
        else if (shared && shared->automatic() && !shared->publicEndpoint)
            ImGui::TextDisabled("Local-network room code. Guests need to be on the same network.");
        else if (hostedRelay.running() && roomPlayers() < 4 && !room.active && !room.starting && !shared)
            ImGui::TextDisabled("No network address is available. Check your connection and host again.");
        if (pendingDiscordInvite) ImGui::TextDisabled("A Discord invite is waiting. Leave this room to review it.");
        if (!discord.joinRequester().empty()) {
            ImGui::Text("%s wants to join from Discord.", discord.joinRequester().c_str());
            ImGui::SameLine();
            if (ImGui::Button("Accept Discord request")) discord.answerRequest(true);
            ImGui::SameLine();
            if (ImGui::Button("Decline")) discord.answerRequest(false);
        }
        const bool host = room.self == 0;
        int connected = 0;
        bool ready = true;
        ImGui::BeginChild("Room seats", {0, 144}, card);
        if (ImGui::BeginTable("Roster", 4, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_BordersInnerV)) {
            for (int i = 0; i < 4; ++i) {
                const auto& m = room.players[i];
                ImGui::TableNextColumn();
                ImGui::TextDisabled("Player %d%s", i + 1, i == 0 ? " / Host" : "");
                if (m.name.empty()) { ImGui::TextDisabled("Open slot"); continue; }
                ++connected;
                ready &= m.ready;
                ImGui::TextUnformatted(m.name.c_str());
                ImGui::TextColored(m.ready ? spirit : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled),
                    "%s%s", m.ready ? "Ready" : "Preparing",
                    room.self == i ? " / You" : m.direct ? " / Direct" : " / Relay");
                unsigned count = 0;
                for (const auto& costumes : m.palettes)
                    count += static_cast<unsigned>(std::ranges::count_if(costumes,
                        [](const auto& colors) { return !usesStock(colors); }));
                if (!m.palettesReady) ImGui::TextDisabled("Syncing colors...");
                else if (!count) ImGui::TextDisabled("Stock colors");
                else {
                    ImGui::TextColored(violet, "%u custom %s", count, count == 1 ? "palette" : "palettes");
                    if (ImGui::IsItemHovered()) {
                        ImGui::BeginTooltip();
                        for (size_t fighter = 0; fighter < fighters.size(); ++fighter) {
                            for (size_t variant = 0; variant < costumeButtons.size(); ++variant) {
                                const auto& colors = m.palettes[fighter][variant];
                                if (usesStock(colors)) continue;
                                ImGui::PushID(static_cast<int>(fighter * costumeButtons.size() + variant));
                                ImGui::Text("%s  %s", fighters[fighter].name, costumeButtons[variant]);
                                for (size_t shade = 0; shade < colors.size(); ++shade) {
                                    if (shade) ImGui::SameLine();
                                    ImGui::PushID(static_cast<int>(shade));
                                    ImGui::ColorButton("##RoomShade", displayColor(colors[shade]),
                                        ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, {14, 14});
                                    ImGui::PopID();
                                }
                                ImGui::PopID();
                            }
                        }
                        ImGui::EndTooltip();
                    }
                }
            }
            ImGui::EndTable();
        }
        ImGui::EndChild();
        ImGui::Spacing();
        if (primary(room.players[room.self].ready ? "Unready" : "Ready", {123, 40}, true)) lobby.ready();
        if (host) {
            ImGui::SameLine();
            ImGui::BeginDisabled(connected < 2 || !ready);
            if (ImGui::Button("Start match", {135, 40})) lobby.start();
            ImGui::EndDisabled();
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%s", roomEnglish() ? "English" : "Japanese");
        ImGui::Spacing();
        heading("Room chat", 20);
        chatPanel(std::max(100.0f, ImGui::GetContentRegionAvail().y - 50));
    }
    void heading(const char* text, float size = 25) { ::heading(text, size); }
    void launcherHeader() {
        const float top = ImGui::GetCursorPosY();
        const auto logo = ImGui::GetCursorScreenPos();
        auto* drawList = ImGui::GetWindowDrawList();
        drawList->AddRectFilled(logo, {logo.x + 38, logo.y + 38}, IM_COL32(28, 32, 54, 255), 8);
        drawList->AddRect(logo, {logo.x + 38, logo.y + 38}, IM_COL32(60, 72, 105, 255), 8);
        drawList->AddBezierCubic({logo.x + 22, logo.y + 8}, {logo.x + 25, logo.y + 16},
            {logo.x + 11, logo.y + 18}, {logo.x + 14, logo.y + 25}, ImGui::GetColorU32(spirit), 2.2f);
        drawList->AddBezierCubic({logo.x + 14, logo.y + 25}, {logo.x + 17, logo.y + 31},
            {logo.x + 31, logo.y + 27}, {logo.x + 25, logo.y + 19}, ImGui::GetColorU32(spirit), 2.2f);
        drawList->AddCircleFilled({logo.x + 13, logo.y + 12}, 1.6f, ImGui::GetColorU32(violet));
        ImGui::Dummy({38, 38});
        ImGui::SameLine();
        ImGui::SetCursorPosY(top + 4);
        displayHeading(title, 24);

        const auto& style = ImGui::GetStyle();
        constexpr float tabWidth = 125;
        const float navWidth = tabWidth * 4 + style.ItemSpacing.x * 3;
        ImGui::SameLine(ImGui::GetWindowWidth() - style.WindowPadding.x - navWidth);
        ImGui::SetCursorPosY(top);
        const Page pages[] = {Page::Play, Page::Online, Page::Controls, Page::Palettes};
        const char* names[] = {"Local play", "Online rooms", "Controls", "Palettes"};
        for (int i = 0; i < 4; ++i) {
            if (i) ImGui::SameLine();
            const bool selected = page == pages[i];
            ImGui::BeginDisabled(i == 0 && lobby.connected());
            ImGui::PushStyleColor(ImGuiCol_Button, selected ? ImGui::GetStyleColorVec4(ImGuiCol_Header) :
                ImVec4(0.08f, 0.08f, 0.13f, 1));
            if (ImGui::Button(names[i], {tabWidth, 38})) page = pages[i];
            ImGui::PopStyleColor();
            ImGui::EndDisabled();
            if (selected) {
                const auto low = ImGui::GetItemRectMin();
                const auto high = ImGui::GetItemRectMax();
                drawList->AddLine({low.x + 13, high.y - 1}, {high.x - 13, high.y - 1},
                    ImGui::GetColorU32(spirit), 2);
            }
        }
        ImGui::Dummy({0, 3});
        ImGui::Separator();
    }
    void launcherFrame() {
        begin(launcher, true);
        SDL_SetRenderDrawColor(launcherRenderer, 12, 12, 23, 255);
        SDL_RenderClear(launcherRenderer);
        const auto* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->Pos);
        ImGui::SetNextWindowSize(viewport->Size);
        constexpr auto rootFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus;
        ImGui::Begin("Makyou launcher", nullptr, rootFlags);
        drawWave(ImGui::GetWindowDrawList(), {viewport->Pos.x, viewport->Pos.y + 81},
            {viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y}, 226.0f, 19);
        launcherHeader();
        if (!mapping.active() &&
            (gamepadBackPressed() || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) &&
            !ImGui::GetIO().WantTextInput && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId) &&
            (page == Page::Controls || page == Page::Palettes)) page = lobby.connected() ? Page::Online : Page::Play;
        if (page != Page::Controls) mapping.cancel();
        const auto status = notice.empty() ? lobby.message() : notice;
        ImGui::Dummy({0, 5});
        ImGui::BeginChild("Main content", {0, status.empty() ? 0.0f : -34.0f},
            ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoBackground);
        switch (page) {
        case Page::Play: files(); break;
        case Page::Online: online(); break;
        case Page::Controls:
            ImGui::BeginChild("Control panel", {}, card);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(12, 5));
            if (controls(settings.profiles, pads, controller, mapping)) persist();
            ImGui::PopStyleVar();
            ImGui::EndChild();
            break;
        case Page::Palettes: editPalettes(); break;
        }
        ImGui::EndChild();
        if (!status.empty()) ImGui::TextColored(amber, "%s", status.c_str());
        ImGui::End();
        draw(launcherRenderer);
    }
    void emulate() {
        auto now = Clock::now();
        if (now < nextFrame) return;
        const bool menu = overlay != Overlay::Closed;
        if (menu && !onlineGame) { nextFrame = now + frameTime; return; }
        const bool input = !menu && SDL_GetKeyboardFocus() == gameWindow;
        const int ticks = static_cast<int>(std::min<int64_t>(3, (now - nextFrame) / frameTime + 1));
        for (int i = 0; i < ticks; ++i) {
            const bool show = i + 1 == ticks;
            if (onlineGame) {
                rollback->frame(input ? pads.input(0, settings.profiles[0], true) : 0, show, true);
            } else {
                Buttons buttons{};
                if (input)
                    for (unsigned slot = 0; slot < buttons.size(); ++slot)
                        buttons[slot] = pads.input(slot, settings.profiles[slot], slot == 0);
                core->frame(buttons, show, true);
            }
        }
        const auto interval = rollback && rollback->framesAhead() > 0.5f ? frameTime + frameTime / 64 : frameTime;
        nextFrame += ticks * interval;
        if (now - nextFrame > 3 * frameTime) nextFrame = now + frameTime;
    }
    void gameFrame() {
        try { emulate(); }
        catch (const std::exception& error) { notice = error.what(); pendingClose = true; return; }
        begin(gameWindow, overlay != Overlay::Closed);
        SDL_SetRenderDrawColor(gameRenderer, 6, 11, 15, 255);
        SDL_RenderClear(gameRenderer);
        core->render(gameRenderer);
        const auto* viewport = ImGui::GetMainViewport();
        const auto size = viewport->Size;
        constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse;
        if (overlay == Overlay::Closed) {
            ImGui::SetNextWindowPos({viewport->Pos.x + size.x - 147, viewport->Pos.y + 9});
            ImGui::SetNextWindowBgAlpha(0.68f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 5));
            ImGui::Begin("Game menu shortcut", nullptr, flags | ImGuiWindowFlags_AlwaysAutoResize);
            if (ImGui::SmallButton("Game menu  Esc")) setOverlay(Overlay::Menu);
            if (rollback && rollback->frames() == 0) ImGui::TextDisabled("Synchronizing...");
            ImGui::End();
            ImGui::PopStyleVar();
        } else {
            if (!mapping.active() && gamepadBackPressed() &&
                !ImGui::GetIO().WantTextInput && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId))
                setOverlay(Overlay::Closed);
            const float width = std::min(680.0f, size.x - 36);
            const float height = std::min(overlay == Overlay::Menu ? 252.0f : 680.0f, size.y - 36);
            ImGui::SetNextWindowPos({viewport->Pos.x + (size.x - width) / 2, viewport->Pos.y + (size.y - height) / 2});
            ImGui::SetNextWindowSize({width, height});
            ImGui::SetNextWindowBgAlpha(0.98f);
            ImGui::Begin("Game overlay", nullptr, flags);
            if (primary("Resume", {105, 0})) setOverlay(Overlay::Closed);
            ImGui::SameLine();
            if (ImGui::Button("Controls")) setOverlay(Overlay::Controls);
            if (onlineGame) {
                ImGui::SameLine();
                if (ImGui::Button("Chat  F2")) setOverlay(Overlay::Chat);
            }
            ImGui::SameLine();
            if (ImGui::Button("Return to launcher")) pendingClose = true;
            ImGui::Separator();
            if (overlay == Overlay::Controls) {
                if (onlineGame) ImGui::TextDisabled("Online matches use Controller 1 for your room slot.");
                if (controls(settings.profiles, pads, controller, mapping)) persist();
            } else if (overlay == Overlay::Chat) {
                heading("Room chat", 24);
                chatPanel(ImGui::GetContentRegionAvail().y - 46);
            } else if (overlay == Overlay::Menu) {
                heading(onlineGame ? "Online match" : "Local match", 26);
                ImGui::TextDisabled("%s", roomEnglish() ? "English cartridge" : "Japanese cartridge");
                if (rollback) ImGui::TextDisabled("%s · %u rollbacks", rollback->status().c_str(), rollback->rollbacks());
                ImGui::TextDisabled("F1 opens controls. %s", onlineGame ? "F2 opens chat." : "Escape closes this menu.");
            }
            ImGui::End();
        }
        draw(gameRenderer);
    }
};
}

int main([[maybe_unused]] int argc, [[maybe_unused]] char** argv) {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, SDL_GetError(), nullptr);
        return 1;
    }
    SDL_InitSubSystem(SDL_INIT_AUDIO);
    int result = 1;
    try {
        App app;
#ifdef MAKYOU_UI_TEST
        if (argc != 4) throw std::runtime_error("Expected: ROM IPS screenshot-directory");
        app.smoke(pathFromUtf8(argv[1]), pathFromUtf8(argv[2]), pathFromUtf8(argv[3]));
        result = 0;
#else
        result = app.loop();
#endif
    } catch (const std::exception& error) {
#ifdef MAKYOU_UI_TEST
        std::fprintf(stderr, "%s\n", error.what());
#else
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, error.what(), nullptr);
#endif
    }
    SDL_Quit();
    return result;
}
