#pragma once

#include <optional>
#include <string>
#include <string_view>

struct RoomInvite {
    std::string relay;
    std::string code;
    bool english = false;

    static std::optional<RoomInvite> make(std::string_view relay, std::string_view code, bool english);
    static std::optional<RoomInvite> parse(std::string_view text);
    std::string token() const;
    std::string chatMessage() const;
};

class DiscordPresence {
public:
    DiscordPresence() = default;
    ~DiscordPresence();
    DiscordPresence(const DiscordPresence&) = delete;
    DiscordPresence& operator=(const DiscordPresence&) = delete;

    static bool supported();
    static bool validApplicationId(std::string_view id);
    void configure(std::string_view id);
    void poll();
    void publish(bool playing, bool online, int players, const std::optional<RoomInvite>& invite);
    std::optional<RoomInvite> takeInvite();
    std::string_view status() const;
    bool ready() const { return connected; }
    const std::string& joinRequester() const { return requestName; }
    void answerRequest(bool accept);

private:
    void shutdown();
    std::string applicationId, lastActivity, requestId, requestName;
    std::optional<RoomInvite> pendingInvite;
    bool connected = false;
    bool joinable = false;
    static DiscordPresence* client;
};
