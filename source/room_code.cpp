#include "room_code.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <utility>

namespace {
constexpr std::string_view invitePrefix = "MKT1/";
constexpr std::string_view automaticPrefix = "MKY1-";
constexpr std::string_view chatPrefix = "Join my Makyou Toususen room. Paste this invite in Online rooms:";
constexpr std::string_view roomAlphabet = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";
constexpr std::string_view base64url = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
constexpr size_t maxInviteSize = 127;
constexpr size_t maxLocalAddresses = 6;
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

bool validRoom(std::string_view code) {
    return code.size() == 8 && std::ranges::all_of(code, [](char c) { return roomAlphabet.find(c) != roomAlphabet.npos; });
}

void appendPort(std::vector<std::uint8_t>& bytes, std::uint16_t port) {
    bytes.push_back(static_cast<std::uint8_t>(port >> 8));
    bytes.push_back(static_cast<std::uint8_t>(port));
}

std::uint16_t readPort(const std::uint8_t* bytes) {
    return static_cast<std::uint16_t>((unsigned(bytes[0]) << 8) | bytes[1]);
}

void appendAddress(std::vector<std::uint8_t>& bytes, std::uint32_t address) {
    const auto* first = reinterpret_cast<const std::uint8_t*>(&address);
    bytes.insert(bytes.end(), first, first + 4);
}

std::uint32_t readAddress(const std::uint8_t* bytes) {
    std::uint32_t address;
    std::memcpy(&address, bytes, sizeof(address));
    return address;
}

std::string encode(const std::vector<std::uint8_t>& bytes) {
    std::string result(automaticPrefix);
    unsigned buffer = 0, bits = 0;
    for (auto byte : bytes) {
        buffer = (buffer << 8) | byte;
        bits += 8;
        while (bits >= 6) {
            bits -= 6;
            result += base64url[(buffer >> bits) & 63u];
        }
    }
    if (bits) result += base64url[(buffer << (6 - bits)) & 63u];
    return result;
}

std::optional<RoomInvite> parseAutomatic(std::string_view code) {
    std::vector<std::uint8_t> bytes;
    unsigned buffer = 0, bits = 0;
    for (char c : code.substr(automaticPrefix.size())) {
        const auto digit = base64url.find(c);
        if (digit == base64url.npos) return std::nullopt;
        buffer = (buffer << 6) | static_cast<unsigned>(digit);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            bytes.push_back(static_cast<std::uint8_t>(buffer >> bits));
        }
    }
    constexpr size_t header = 18;
    if (bytes.size() < header + 4 || bytes[0] > 1 || bytes[17] > maxLocalAddresses ||
        bytes.size() != header + 4 * bytes[17] + 4) return std::nullopt;
    const auto mapped = NetworkEndpoint{readAddress(bytes.data() + 11), readPort(bytes.data() + 15)};
    std::vector<std::uint32_t> addresses;
    for (size_t i = 0; i < bytes[17]; ++i) addresses.push_back(readAddress(bytes.data() + header + 4 * i));
    auto invite = RoomInvite::makeAutomatic(
        {reinterpret_cast<const char*>(bytes.data() + 1), 8}, bytes[0] != 0,
        mapped, readPort(bytes.data() + 9), std::move(addresses));
    // The canonical encoding also verifies the checksum and unused trailing bits.
    return invite && invite->token() == code ? std::move(invite) : std::nullopt;
}
}

bool valid_peer_ipv4(std::uint32_t address) {
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(&address);
    return bytes[0] > 0 && bytes[0] != 127 && bytes[0] < 224 &&
        !(bytes[0] == 169 && bytes[1] == 254);
}

std::optional<RoomInvite> RoomInvite::make(std::string_view relay, std::string_view code, bool english) {
    if (!validRoom(code)) return std::nullopt;
    const auto address = shareableRelay(relay);
    if (!address) return std::nullopt;
    RoomInvite invite{*address, std::string(code), english, {}, 0, {}};
    return invite.token().size() <= maxInviteSize ? std::optional(std::move(invite)) : std::nullopt;
}

std::optional<RoomInvite> RoomInvite::makeAutomatic(std::string_view code, bool english, NetworkEndpoint mapped,
        std::uint16_t port, std::vector<std::uint32_t> local) {
    if (!validRoom(code) || !port || (!mapped && (mapped.ipv4 || mapped.port)) ||
        (mapped && !valid_peer_ipv4(mapped.ipv4)) || (!mapped && local.empty()) ||
        local.size() > maxLocalAddresses || !std::ranges::all_of(local, valid_peer_ipv4)) return std::nullopt;
    return RoomInvite{{}, std::string(code), english, mapped, port, std::move(local)};
}

std::optional<RoomInvite> RoomInvite::parse(std::string_view text) {
    text = trim(text);
    if (text.starts_with(chatPrefix)) text = trim(text.substr(chatPrefix.size()));
    if (text.size() > maxInviteSize) return std::nullopt;
    if (text.starts_with(automaticPrefix)) return parseAutomatic(text);
    if (!text.starts_with(invitePrefix) || text.size() < 17) return std::nullopt;
    text.remove_prefix(invitePrefix.size());
    if ((text[0] != 'J' && text[0] != 'E') || text[1] != '/' || text[10] != '/') return std::nullopt;
    return make(text.substr(11), text.substr(2, 8), text[0] == 'E');
}

std::string RoomInvite::token() const {
    if (automatic()) {
        std::vector<std::uint8_t> bytes{static_cast<std::uint8_t>(english)};
        bytes.insert(bytes.end(), code.begin(), code.end());
        appendPort(bytes, localPort);
        appendAddress(bytes, publicEndpoint.ipv4);
        appendPort(bytes, publicEndpoint.port);
        bytes.push_back(static_cast<std::uint8_t>(localAddresses.size()));
        for (auto address : localAddresses) appendAddress(bytes, address);
        const auto checksum = SDL_crc32(0, bytes.data(), bytes.size());
        for (unsigned shift = 0; shift < 32; shift += 8)
            bytes.push_back(static_cast<std::uint8_t>(checksum >> shift));
        return encode(bytes);
    }
    return std::string(invitePrefix) + (english ? "E/" : "J/") + code + '/' + relay;
}

std::string RoomInvite::chatMessage() const { return std::string(chatPrefix) + "\n" + token(); }
