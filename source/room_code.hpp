#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct NetworkEndpoint {
    std::uint32_t ipv4 = 0; // IPv4 bytes in network order.
    std::uint16_t port = 0;
    bool operator==(const NetworkEndpoint&) const = default;
    explicit operator bool() const { return ipv4 && port; }
};

bool valid_peer_ipv4(std::uint32_t address);

struct RoomInvite {
    std::string relay;
    std::string code;
    bool english = false;
    NetworkEndpoint publicEndpoint;
    std::uint16_t localPort = 0;
    std::vector<std::uint32_t> localAddresses;

    bool automatic() const { return localPort != 0; }
    static std::optional<RoomInvite> make(std::string_view relay, std::string_view code, bool english);
    static std::optional<RoomInvite> makeAutomatic(std::string_view code, bool english, NetworkEndpoint mapped,
        std::uint16_t port, std::vector<std::uint32_t> local);
    static std::optional<RoomInvite> parse(std::string_view text);
    std::string token() const;
    std::string chatMessage() const;
};
