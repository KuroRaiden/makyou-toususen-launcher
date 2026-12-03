#include "discord.hpp"
#include "core.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <utility>

#ifdef MAKYOU_DISCORD_RPC
#include <discord_rpc.h>
#endif

namespace {
constexpr std::string_view invitePrefix = "MKT1/";
constexpr std::string_view chatPrefix = "Join my Makyou Toususen room. Paste this invite in Online rooms:";
constexpr std::string_view roomAlphabet = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";
constexpr size_t maxInviteSize = 127;
constexpr unsigned defaultRelayPort = 27860;

bool digit(char c) { return c >= '0' && c <= '9'; }
bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

std::string_view trim(std::string_view text) {
    constexpr std::string_view space = " \t\r\n";
    const auto begin = text.find_first_not_of(space);
    if (begin == std::string_view::npos) return {};
    return text.substr(begin, text.find_last_not_of(space) - begin + 1);
}

bool parseNumber(std::string_view text, unsigned& number) {
    if (text.empty()) return false;
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, number);
    return result.ec == std::errc{} && result.ptr == end;
}

bool usableIpv4(std::string_view host) {
    std::array<unsigned, 4> octets{};
    for (size_t i = 0; i < octets.size(); ++i) {
        const auto dot = host.find('.');
        if ((dot == std::string_view::npos) != (i == octets.size() - 1)) return false;
        const auto octet = host.substr(0, dot);
        if (!parseNumber(octet, octets[i]) || octets[i] > 255 ||
            (octet.size() > 1 && octet.front() == '0')) return false;
        if (dot != std::string_view::npos) host.remove_prefix(dot + 1);
    }
    return octets[0] > 0 && octets[0] != 127 && octets[0] < 224;
}

bool validHostname(std::string_view host) {
    while (!host.empty()) {
        const auto dot = host.find('.');
        const auto label = host.substr(0, dot);
        if (label.empty() || label.size() > 63 || label.front() == '-' || label.back() == '-' ||
            !std::ranges::all_of(label, [](char c) { return letter(c) || digit(c) || c == '-'; })) return false;
        if (dot == std::string_view::npos) return true;
        host.remove_prefix(dot + 1);
    }
    return false;
}

std::optional<std::string> shareableRelay(std::string_view address) {
    address = trim(address);
    if (address.empty() || address.size() > maxInviteSize) return std::nullopt;
    const auto colon = address.find(':');
    std::string host(address.substr(0, colon));
    std::ranges::transform(host, host.begin(), [](char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    });
    if (host.ends_with('.')) host.pop_back();
    if (host.empty() || host == "localhost" || host.ends_with(".localhost")) return std::nullopt;
    if (std::ranges::all_of(host, [](char c) { return digit(c) || c == '.'; })) {
        if (!usableIpv4(host)) return std::nullopt;
    } else if (!validHostname(host) || (host.starts_with("0x") &&
        std::ranges::all_of(std::string_view(host).substr(2), [](char c) { return digit(c) || (c >= 'a' && c <= 'f'); }))) {
        return std::nullopt;
    }
    unsigned port = defaultRelayPort;
    if (colon != std::string_view::npos &&
        (!parseNumber(address.substr(colon + 1), port) || port == 0 || port > 65535)) return std::nullopt;
    return host + ':' + std::to_string(port);
}
}

std::optional<RoomInvite> RoomInvite::make(std::string_view relay, std::string_view code, bool english) {
    if (code.size() != 8 || !std::ranges::all_of(code, [](char c) { return roomAlphabet.find(c) != roomAlphabet.npos; }))
        return std::nullopt;
    const auto address = shareableRelay(relay);
    if (!address) return std::nullopt;
    RoomInvite invite{*address, std::string(code), english};
    return invite.token().size() <= maxInviteSize ? std::optional(std::move(invite)) : std::nullopt;
}

std::optional<RoomInvite> RoomInvite::parse(std::string_view text) {
    text = trim(text);
    if (text.starts_with(chatPrefix)) text = trim(text.substr(chatPrefix.size()));
    if (!text.starts_with(invitePrefix) || text.size() > maxInviteSize || text.size() < 17) return std::nullopt;
    text.remove_prefix(invitePrefix.size());
    if ((text[0] != 'J' && text[0] != 'E') || text[1] != '/' || text[10] != '/') return std::nullopt;
    return make(text.substr(11), text.substr(2, 8), text[0] == 'E');
}

std::string RoomInvite::token() const {
    return std::string(invitePrefix) + (english ? "E/" : "J/") + code + '/' + relay;
}

std::string RoomInvite::chatMessage() const { return std::string(chatPrefix) + "\n" + token(); }

DiscordPresence* DiscordPresence::client = nullptr;

DiscordPresence::~DiscordPresence() { shutdown(); }

bool DiscordPresence::supported() {
#ifdef MAKYOU_DISCORD_RPC
    return true;
#else
    return false;
#endif
}

bool DiscordPresence::validApplicationId(std::string_view id) {
    if (id.size() < 17 || id.size() > 20 || id.front() == '0') return false;
    uint64_t number;
    const auto end = id.data() + id.size();
    const auto parsed = std::from_chars(id.data(), end, number);
    return parsed.ec == std::errc{} && parsed.ptr == end;
}

void DiscordPresence::configure(std::string_view id) {
    if (applicationId == id || (!id.empty() && !validApplicationId(id))) return;
    shutdown();
    if (id.empty() || !supported()) return;
    applicationId = id;
#ifdef MAKYOU_DISCORD_RPC
    client = this;
    DiscordEventHandlers callbacks{};
    callbacks.ready = [](const DiscordUser*) {
        client->connected = true;
        client->lastActivity.clear();
    };
    callbacks.disconnected = [](int, const char*) {
        client->connected = false;
        client->lastActivity.clear();
        client->requestId.clear();
        client->requestName.clear();
    };
    callbacks.joinGame = [](const char* secret) {
        if (secret)
            if (auto invite = RoomInvite::parse(secret)) client->pendingInvite = std::move(invite);
    };
    callbacks.joinRequest = [](const DiscordUser* user) {
        if (!user || !user->userId || !user->username) return;
        const std::string_view id(user->userId);
        if (!client->joinable || (!client->requestId.empty() && client->requestId != id)) {
            Discord_Respond(user->userId, DISCORD_REPLY_IGNORE);
            return;
        }
        if (validApplicationId(id)) {
            client->requestId = id;
            client->requestName = user->username;
        }
    };
    // A portable launcher can be moved. Receiving joins while open does not
    // require registering an executable location in the Windows registry.
    Discord_Initialize(applicationId.c_str(), &callbacks, 0, nullptr);
#endif
}

void DiscordPresence::shutdown() {
#ifdef MAKYOU_DISCORD_RPC
    if (!applicationId.empty()) {
        Discord_ClearPresence();
        Discord_Shutdown();
    }
#endif
    client = nullptr;
    applicationId.clear();
    requestId.clear();
    requestName.clear();
    lastActivity.clear();
    pendingInvite.reset();
    connected = joinable = false;
}

void DiscordPresence::poll() {
#ifdef MAKYOU_DISCORD_RPC
    if (!applicationId.empty()) Discord_RunCallbacks();
#endif
}

void DiscordPresence::publish(bool playing, bool online, int players, const std::optional<RoomInvite>& invite) {
    joinable = invite.has_value() && !playing && players >= 1 && players < 4;
    if (!joinable && !requestId.empty()) answerRequest(false);
#ifdef MAKYOU_DISCORD_RPC
    if (!connected) return;
    const char* details = playing ? (online ? "Playing online" : "Playing locally") : online ? "In an online room" : "";
    const auto secret = joinable ? invite->token() : std::string{};
    const auto signature = std::string(details) + '|' + std::to_string(players) + '|' + secret;
    if (lastActivity == signature) return;
    lastActivity = signature;
    if (!*details) {
        Discord_ClearPresence();
        return;
    }
    DiscordRichPresence activity{};
    activity.details = details;
    std::string partyId;
    if (joinable) {
        partyId = sha256(Bytes(secret.begin(), secret.end()));
        activity.state = invite->english ? "English" : "Japanese";
        activity.partyId = partyId.c_str();
        activity.partySize = players;
        activity.partyMax = 4;
        activity.joinSecret = secret.c_str();
    }
    Discord_UpdatePresence(&activity);
#else
    (void)online;
#endif
}

std::optional<RoomInvite> DiscordPresence::takeInvite() { return std::exchange(pendingInvite, std::nullopt); }

std::string_view DiscordPresence::status() const {
    if (!supported()) return "Native Discord support is unavailable in this build.";
    if (applicationId.empty()) return "Set an application ID to enable Discord Rich Presence.";
    return connected ? "Connected to Discord desktop." : "Waiting for Discord desktop...";
}

void DiscordPresence::answerRequest(bool accept) {
#ifdef MAKYOU_DISCORD_RPC
    if (connected && !requestId.empty())
        Discord_Respond(requestId.c_str(), accept && joinable ? DISCORD_REPLY_YES : DISCORD_REPLY_NO);
#else
    (void)accept;
#endif
    requestId.clear();
    requestName.clear();
}
