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
