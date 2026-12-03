#include "core.hpp"
#include "net.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <thread>

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

uint32_t checksum(Core& core) {
    Bytes state(core.stateSize());
    if (!core.save(state.data(), state.size())) throw std::runtime_error("Could not serialize the core.");
    return SDL_crc32(0, state.data(), state.size());
}

Buttons sample(unsigned frame) {
    Buttons buttons{};
    for (unsigned slot = 0; slot < 4; ++slot)
        if ((frame / (slot * 5 + 7)) % 2) buttons[slot] = static_cast<uint16_t>(1u << (4 + slot));
    if (frame > 420 && frame < 460) buttons[0] |= 1u << RETRO_DEVICE_ID_JOYPAD_START;
    return buttons;
}

PlayerPalettes samplePalettes(int slot) {
    PlayerPalettes colors{};
    FighterPalette sampleColors{0x014, 0x044, 0x158, 0x1ce, 0x1a5, 0x1ed, 0x02b, 0x07f, 0x0a6, 0x137};
    sampleColors[6] = static_cast<uint16_t>(sampleColors[6] + slot);
    for (auto& costumes : colors) {
        for (size_t variant = 0; variant < costumes.size(); ++variant) {
            costumes[variant] = sampleColors;
            costumes[variant][1] += static_cast<uint16_t>(variant);
        }
    }
    if (!validPalettes(colors)) throw std::runtime_error("The verification palette must be valid.");
    return colors;
}

Buttons battle(unsigned frame) {
    Buttons buttons{};
    constexpr unsigned startPulses[]{1260, 1313, 1366, 1419, 1472, 1592, 1673, 1780, 1990, 2190};
    constexpr unsigned downPulses[]{1579, 1754, 1767};
    if (std::ranges::find(startPulses, frame) != std::end(startPulses))
        buttons[0] = 1u << RETRO_DEVICE_ID_JOYPAD_START;
    if (std::ranges::find(downPulses, frame) != std::end(downPulses))
        buttons[0] = 1u << RETRO_DEVICE_ID_JOYPAD_DOWN;
    for (unsigned slot = 0; slot < 4; ++slot) {
        if (frame == 1875 + 24 * slot || frame == 2115 + 9 * slot)
            buttons[slot] = 1u << RETRO_DEVICE_ID_JOYPAD_B;
    }
    if (frame > 2210) buttons = sample(frame);
    return buttons;
}

int main(int argc, char** argv) {
    try {
        if (argc < 6) throw std::runtime_error("Expected: core ROM IPS language mode [server name code frames]");
        const auto english = std::string(argv[4]) == "en";
        const auto mode = std::string(argv[5]);
        auto rom = gameBytes(pathFromUtf8(argv[2]), pathFromUtf8(argv[3]), english);
        const auto romHash = sha256(rom);
        Core core;
        core.open(fs::absolute(pathFromUtf8(argv[1])), std::move(rom), nullptr, false);
        if (mode == "stress") {
            constexpr unsigned frames = 650;
            std::array<uint32_t, frames> baseline{};
            std::vector<Bytes> saves;
            for (unsigned f = 0; f < frames; ++f) {
                if (f % 7 == 0) {
                    saves.emplace_back(core.stateSize());
                    if (!core.save(saves.back().data(), saves.back().size())) throw std::runtime_error("Could not save state.");
                }
                core.frame(sample(f), false, false);
                baseline[f] = core.syncChecksum();
            }
            unsigned failed = 0;
            for (unsigned f = 0; f + 9 < frames; f += 7) {
                if (!core.load(saves[f / 7].data(), saves[f / 7].size())) throw std::runtime_error("Could not reload state.");
                for (unsigned n = f; n < f + 9; ++n) {
                    core.frame(sample(n), false, false);
                    if (core.syncChecksum() != baseline[n]) {
                        if (failed++ < 12) std::printf("Replay from frame %u first differs at %u (%08x vs %08x)\n",
                            f, n, core.syncChecksum(), baseline[n]);
                        break;
                    }
                }
            }
            std::printf("Round-trip mismatches: %u / %zu (%s)\n", failed, saves.size(), english ? "en" : "ja");
            return failed ? 1 : 0;
        }
        if (mode == "local") {
            for (int i = 0; i < 420; ++i) core.frame({}, false, false);
            Bytes start(core.stateSize());
            if (!core.save(start.data(), start.size())) throw std::runtime_error("Could not save local state.");
            std::array<uint32_t, 4> samples{};
            for (unsigned slot = 0; slot < samples.size(); ++slot) {
                if (!core.load(start.data(), start.size())) throw std::runtime_error("Could not reload local state.");
                for (int i = 0; i < 72; ++i) {
                    Buttons inputs{};
                    if (i < 48) inputs[slot] = 1u << RETRO_DEVICE_ID_JOYPAD_START;
                    core.frame(inputs, false, false);
                }
                samples[slot] = checksum(core);
            }
            std::printf("%s %.3f Hz, %zu-byte state, slots %08x %08x %08x %08x\n",
                romHash.c_str(), core.av.timing.fps, core.stateSize(), samples[0], samples[1], samples[2], samples[3]);
            if (!core.load(start.data(), start.size())) throw std::runtime_error("Could not restore the initial state.");
            for (int i = 0; i < 72; ++i)
                core.frame({static_cast<uint16_t>(i < 48 ? 1u << RETRO_DEVICE_ID_JOYPAD_START : 0), 0, 0, 0}, false, false);
            if (checksum(core) != samples[0]) throw std::runtime_error("The core failed deterministic replay.");
            return 0;
        }
        if (argc != 10) throw std::runtime_error("Expected: server name code/I-am-host frames");
        const auto server = std::string(argv[6]);
        const auto name = std::string(argv[7]);
        const auto codeArg = std::string(argv[8]);
        const bool host = codeArg == "host";
        const unsigned target = std::stoul(argv[9]);
        const auto version = romHash + sha256(fileBytes(pathFromUtf8(argv[1]), 40 * 1024 * 1024));
        const auto fingerprint = sha256(Bytes(version.begin(), version.end()));
        const bool codeMode = mode == "code";
        const bool discoveryFixture = codeMode && server != "lan" && server != "internet";
        NatOptions options;
        if (codeMode && server == "lan") {
            options.stun.clear();
            options.autopunch = {};
            options.timeout_ms = 1;
        } else if (discoveryFixture) {
            const auto colon = server.find(':');
            if (colon == std::string::npos) throw std::runtime_error("Expected an IPv4 discovery fixture and port.");
            options.autopunch = {server.substr(0, colon), static_cast<uint16_t>(std::stoul(server.substr(colon + 1)))};
            options.stun = {options.autopunch};
        }
        HostedRelay hosted;
        Lobby lobby;
        if (codeMode && host) {
            const auto port = hosted.open(options);
            lobby.connect("127.0.0.1:" + std::to_string(port), name, "", fingerprint);
        } else if (codeMode) {
            const auto invite = RoomInvite::parse(codeArg);
            if (!invite || !invite->automatic() || invite->english != english)
                throw std::runtime_error("Expected a room code for the selected game language.");
            lobby.connect(*invite, name, fingerprint, {}, options);
        } else {
            lobby.connect(server, name, host ? "" : codeArg, fingerprint);
        }
        std::unique_ptr<Rollback> session;
        const auto waitUntil = Clock::now() + 70s;
        auto next = Clock::now();
        bool announced = false, requested = false, chatted = false, ready = false;
        bool sawActiveChat = false;
        unsigned frame = 0, directs = 0;
        uint32_t result = 0;
        while (Clock::now() < waitUntil) {
            hosted.tick();
            lobby.tick();
            const auto& room = lobby.view();
            if (!lobby.connected()) throw std::runtime_error(lobby.message());
            if (room.self >= 0) {
                if (!announced) {
                    auto code = room.code;
                    if (codeMode && host) {
                        if (hosted.discovering()) {
                            SDL_Delay(1);
                            continue;
                        }
                        auto invite = hosted.invite(room.code, english);
                        if (!invite || (discoveryFixture && !invite->publicEndpoint))
                            throw std::runtime_error("Could not generate an automatic room code.");
                        if (discoveryFixture) invite->localAddresses.clear();
                        code = invite->token();
                        const auto decoded = RoomInvite::parse(code);
                        if (!decoded || decoded->token() != code || decoded->code != room.code || decoded->english != english)
                            throw std::runtime_error("Automatic room code lost its room details.");
                        auto damaged = code;
                        damaged[8] = damaged[8] == 'A' ? 'B' : 'A';
                        if (RoomInvite::parse(damaged)) throw std::runtime_error("A damaged room code was accepted.");
                    }
                    std::printf("ROOM %s %s\n", code.c_str(), name.c_str());
                    std::fflush(stdout);
                    lobby.say("Ready from " + name);
                    lobby.setPalettes(samplePalettes(room.self));
                    announced = true;
                }
                if (!ready && room.players[room.self].palettes == samplePalettes(room.self)) {
                    lobby.ready();
                    ready = true;
                }
                if (host && !requested && std::ranges::all_of(room.players, [](const Member& player) {
                        return !player.name.empty() && player.ready;
                    })) {
                    lobby.start();
                    requested = true;
                }
                if (room.active && !session) {
                    MatchPalettes colors{};
                    for (size_t slot = 0; slot < room.players.size(); ++slot) {
                        colors[slot] = room.players[slot].palettes;
                        if (colors[slot] != samplePalettes(static_cast<int>(slot)))
                            throw std::runtime_error("A friend's advertised colors did not arrive before the match.");
                    }
                    core.setPalettes(colors);
                    session = std::make_unique<Rollback>(core, lobby);
                }
                if (session && room.active && Clock::now() >= next) {
                    frame = session->frames();
                    const uint16_t input = frame < target - 110
                        ? (target > 1200 ? battle(frame) : sample(frame))[room.self] : 0;
                    if (frame == target && result == 0) {
                        result = core.syncChecksum();
                        for (size_t slot = 0; slot < room.players.size(); ++slot)
                            if (static_cast<int>(slot) != room.self && room.players[slot].direct) ++directs;
                    }
                    session->frame(input, false, false);
                    if (frame >= 90 && !chatted) {
                        lobby.say("In-game from " + name);
                        chatted = true;
                    }
                    if (frame > target + 90 && host) lobby.end();
                    const auto interval = session->framesAhead() > 0.5f ? 16930us : 16688us;
                    next += interval;
                    if (next + 50ms < Clock::now()) next = Clock::now() + interval;
                } else if (session && !room.active) {
                    if (frame < target) throw std::runtime_error("Match ended before the target frame.");
                    sawActiveChat = std::ranges::count_if(room.chat, [](const ChatLine& line) {
                        return line.text.starts_with("In-game from ");
                    }) == 4;
                    break;
                }
            }
            SDL_DelayPrecise(1000000);
        }
        if (!session || !result || !sawActiveChat)
            throw std::runtime_error("Netplay verification did not finish. Last frame: " + std::to_string(frame));
        std::printf("PASS %s frame=%u crc=%08x rollbacks=%u chat=%zu direct=%u\n",
            name.c_str(), target, result, session->rollbacks(), lobby.view().chat.size(), directs);
        std::fflush(stdout);
        std::this_thread::sleep_for(250ms);
        lobby.leave();
        hosted.tick();
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
