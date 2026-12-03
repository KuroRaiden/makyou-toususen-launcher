#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "palettes.hpp"
#include "nat_traversal.hpp"

class Core;
struct Member {
    std::string name;
    bool ready = false;
    bool direct = false;
    bool palettesReady = true;
    PlayerPalettes palettes{};
};
struct ChatLine { uint32_t number; std::string from, text; };
struct RoomView {
    std::array<Member, 4> players;
    std::string code;
    bool active = false;
    bool starting = false;
    int self = -1;
    uint32_t match = 0;
    std::vector<ChatLine> chat;
};

class Lobby {
public:
    Lobby();
    ~Lobby();
    Lobby(const Lobby&) = delete;
    Lobby& operator=(const Lobby&) = delete;

    void connect(const std::string& server, const std::string& name, const std::string& code,
                 const std::string& fingerprint, const PlayerPalettes& palettes = {});
    void connect(const RoomInvite& invite, const std::string& name, const std::string& fingerprint,
                 const PlayerPalettes& palettes = {}, NatOptions options = {});
    void tick();
    void leave();
    void ready();
    void start();
    void end();
    void say(const std::string& text);
    void setPalettes(const PlayerPalettes& palettes);
    const RoomView& view() const;
    const std::string& message() const;
    bool connected() const;

private:
    void prepare(const std::string& name, const std::string& code, const std::string& fingerprint,
                 const PlayerPalettes& palettes);
    friend class Rollback;
    struct Impl;
    std::unique_ptr<Impl> impl;
};

class HostedRelay {
public:
    HostedRelay();
    ~HostedRelay();
    std::uint16_t open(NatOptions options = {});
    void tick();
    void close();
    bool running() const;
    bool discovering() const;
    std::optional<RoomInvite> invite(std::string_view code, bool english) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

class Rollback {
public:
    Rollback(Core& core, Lobby& lobby);
    ~Rollback();
    Rollback(const Rollback&) = delete;
    Rollback& operator=(const Rollback&) = delete;
    bool frame(uint16_t input, bool show, bool sound);
    std::string status() const;
    unsigned rollbacks() const;
    unsigned frames() const;
    float framesAhead() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

int runRelay(uint16_t port, bool localOnly);
