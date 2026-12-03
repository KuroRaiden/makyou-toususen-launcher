#include <winsock2.h>
#include <ws2tcpip.h>
#include <mswsock.h>
#include <windows.h>
#include <bcrypt.h>
#include "net.hpp"
#include "core.hpp"
#include <gekkonet.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <stdexcept>
#include <utility>

namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
using Time = Clock::time_point;
constexpr uint16_t defaultPort = 27860;
constexpr size_t wireLimit = 1220;
constexpr uint8_t protocolVersion = 3;
static_assert(120 + sizeof(PlayerPalettes) <= wireLimit);
constexpr int lobbyLimit = 64;
constexpr char alphabet[] = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";
enum Type : uint8_t { Hello = 1, Error, Ping, Snapshot, Ready, Start, End, Say, Line, Leave,
                      Gameplay, Forward, Punch, PunchAck, Appearance, Swatches };

bool same(const sockaddr_in& a, const sockaddr_in& b) {
    return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
}

uint64_t randomNumber() {
    uint64_t value{};
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&value), sizeof value, BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
        throw std::runtime_error("Windows could not create a room token.");
    return value ? value : 1;
}

struct Packet {
    Bytes bytes;
    explicit Packet(Type type) : bytes{'M', 'L', protocolVersion, type} {}
    void n(uint64_t value, int count = 1) {
        while (count--) bytes.push_back(static_cast<uint8_t>(value >> (count * 8)));
    }
    void string(const std::string& value) {
        n(value.size());
        bytes.insert(bytes.end(), value.begin(), value.end());
    }
    void address(const sockaddr_in& addr) {
        n(ntohl(addr.sin_addr.s_addr), 4);
        n(ntohs(addr.sin_port), 2);
    }
    void palettes(const PlayerPalettes& colors) {
        for (const auto& fighter : colors)
            for (const auto& costume : fighter)
                for (const auto color : costume) n(color, 2);
    }
};

struct Reader {
    const uint8_t* data;
    size_t len;
    size_t pos = 4;
    bool valid = true;

    bool header() const { return len >= 4 && data[0] == 'M' && data[1] == 'L' && data[2] == protocolVersion; }
    Type type() const { return static_cast<Type>(data[3]); }
    uint64_t n(int count = 1) {
        if (len - pos < static_cast<size_t>(count)) { valid = false; return 0; }
        uint64_t value = 0;
        while (count--) value = (value << 8) | data[pos++];
        return value;
    }
    std::string string(size_t maximum) {
        const auto size = n();
        if (size > maximum || len - pos < size) { valid = false; return {}; }
        std::string value(reinterpret_cast<const char*>(data + pos), static_cast<size_t>(size));
        pos += static_cast<size_t>(size);
        if (std::ranges::any_of(value, [](unsigned char c) { return c < 32 || c == 127; })) valid = false;
        return value;
    }
    sockaddr_in address() {
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(static_cast<u_long>(n(4)));
        addr.sin_port = htons(static_cast<u_short>(n(2)));
        return addr;
    }
    PlayerPalettes palettes() {
        PlayerPalettes colors{};
        for (auto& fighter : colors)
            for (auto& costume : fighter)
                for (auto& color : costume) color = static_cast<uint16_t>(n(2));
        if (!validPalettes(colors)) valid = false;
        return colors;
    }
    bool done() const { return valid && pos == len; }
};

struct Udp {
    SOCKET fd = INVALID_SOCKET;
    uint16_t port = 0;
    Udp() = default;
    Udp(const Udp&) = delete;
    Udp& operator=(const Udp&) = delete;
    ~Udp() { close(); }
    void close() {
        if (fd == INVALID_SOCKET) return;
        closesocket(fd);
        WSACleanup();
        fd = INVALID_SOCKET;
    }
    void open(uint16_t number, bool localOnly) {
        close();
        WSADATA data;
        if (WSAStartup(MAKEWORD(2, 2), &data)) throw std::runtime_error("Could not initialize Winsock.");
        fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (fd == INVALID_SOCKET) { WSACleanup(); throw std::runtime_error("Could not create a UDP socket."); }
        const BOOL exclusive = TRUE;
        setsockopt(fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive), sizeof exclusive);
        BOOL reportUnreachable = FALSE;
        DWORD bytesReturned = 0;
        WSAIoctl(fd, SIO_UDP_CONNRESET, &reportUnreachable, sizeof reportUnreachable, nullptr, 0,
            &bytesReturned, nullptr, nullptr);
        u_long nonblocking = 1;
        ioctlsocket(fd, FIONBIO, &nonblocking);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(localOnly ? INADDR_LOOPBACK : INADDR_ANY);
        addr.sin_port = htons(number);
        if (bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr))
            throw std::runtime_error("Could not bind UDP port " + std::to_string(number) + ".");
        int len = sizeof addr;
        getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len);
        port = ntohs(addr.sin_port);
    }
    bool send(const sockaddr_in& addr, std::span<const uint8_t> bytes) const {
        return addr.sin_port &&
            sendto(fd, reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()), 0,
                reinterpret_cast<const sockaddr*>(&addr), sizeof addr) == static_cast<int>(bytes.size());
    }
    int read(std::array<uint8_t, wireLimit>& buf, sockaddr_in& from) const {
        int size = sizeof from;
        return recvfrom(fd, reinterpret_cast<char*>(buf.data()), static_cast<int>(buf.size()), 0,
            reinterpret_cast<sockaddr*>(&from), &size);
    }
};

sockaddr_in toSocketAddress(NetworkEndpoint endpoint) {
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = endpoint.ipv4;
    address.sin_port = htons(endpoint.port);
    return address;
}

bool loopbackAddress(const sockaddr_in& address) {
    return (ntohl(address.sin_addr.s_addr) >> 24) == 127;
}

sockaddr_in lookup(const std::string& server) {
    const auto split = server.find(':');
    const auto host = server.substr(0, split);
    const auto port = split == std::string::npos ? std::to_string(defaultPort) : server.substr(split + 1);
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_flags = AI_NUMERICSERV;
    addrinfo* result = nullptr;
    if (host.empty() || getaddrinfo(host.c_str(), port.c_str(), &hints, &result))
        throw std::runtime_error("Could not resolve the lobby server. Enter an IPv4 address or hostname.");
    const auto address = *reinterpret_cast<const sockaddr_in*>(result->ai_addr);
    freeaddrinfo(result);
    if (!address.sin_port) throw std::runtime_error("Choose a nonzero lobby server port.");
    return address;
}

bool roomCode(const std::string& s) {
    return s.size() == 8 && std::ranges::all_of(s, [](char c) { return c && std::strchr(alphabet, c); });
}

struct Peer {
    sockaddr_in address{};
    uint64_t id = 0;
    uint64_t seenRequest = 0;
    uint32_t chatAck = 0;
    std::string name;
    PlayerPalettes palettes{};
    uint32_t appearance = 0;
    std::array<uint32_t, 4> paletteAcks{};
    Time last{};
    Time rateTime{};
    unsigned packets = 0;
    uint16_t punchPort = 0;
    bool ready = false;
};

struct Room {
    std::string code, fingerprint;
    std::array<Peer, 4> players;
    uint64_t cookie = 0;
    uint32_t match = 0, sequence = 0, revision = 0, appearance = 0;
    bool active = false;
    Time started{};
    std::deque<ChatLine> chat;
    void stop() {
        active = false;
        for (auto& peer : players) peer.ready = false;
    }
};

void sendError(const Udp& udp, const sockaddr_in& to, uint64_t id, const std::string& err) {
    Packet packet(Error);
    packet.n(id, 8);
    packet.string(err);
    udp.send(to, packet.bytes);
}

void broadcast(const Udp& udp, Room& room) {
    const auto now = Clock::now();
    ++room.revision;
    for (unsigned i = 0; i < room.players.size(); ++i) {
        const auto& recipient = room.players[i];
        if (!recipient.id) continue;
        Packet packet(Snapshot);
        packet.n(recipient.id, 8);
        packet.n(room.cookie, 8);
        packet.n(recipient.seenRequest, 8);
        packet.n(room.revision, 4);
        packet.n(i);
        packet.n(room.match, 4);
        packet.n(room.active);
        const auto untilStart = std::chrono::duration_cast<std::chrono::milliseconds>(room.started - now).count();
        packet.n(room.active ? std::max<int64_t>(0, untilStart) : 0, 2);
        packet.n(room.chat.empty() ? room.sequence + 1 : room.chat.front().number, 4);
        packet.string(room.code);
        for (const auto& peer : room.players) {
            packet.string(peer.name);
            packet.n(peer.ready);
            packet.address(peer.address);
            packet.n(peer.appearance, 4);
        }
        udp.send(recipient.address, packet.bytes);
        for (size_t slot = 0; slot < room.players.size(); ++slot) {
            const auto& peer = room.players[slot];
            if (!peer.id || recipient.paletteAcks[slot] == peer.appearance) continue;
            Packet colors(Swatches);
            colors.n(recipient.id, 8);
            colors.n(room.cookie, 8);
            colors.n(slot);
            colors.n(peer.appearance, 4);
            colors.palettes(peer.palettes);
            udp.send(recipient.address, colors.bytes);
        }
        unsigned sent = 0;
        for (const auto& line : room.chat) {
            if (line.number <= recipient.chatAck) continue;
            if (sent++ == 12) break;
            Packet chat(Line);
            chat.n(recipient.id, 8);
            chat.n(line.number, 4);
            chat.string(line.from);
            chat.string(line.text);
            udp.send(recipient.address, chat.bytes);
        }
    }
}

// Autopunch relay wire format. Limit it to members of the same lobby.
void autopunch(const Udp& udp, std::map<std::string, Room>& rooms,
               const sockaddr_in& from, const uint8_t* bytes, size_t length) {
    if (length != 2 && length != 8) return;
    Room* room = nullptr;
    Peer* sender = nullptr;
    for (auto& [code, candidate] : rooms) {
        const auto member = std::ranges::find_if(candidate.players, [&](const Peer& member) {
            return member.id && same(from, member.address);
        });
        if (member != candidate.players.end()) { room = &candidate; sender = &*member; break; }
    }
    if (!sender) return;
    const auto now = Clock::now();
    if (now - sender->rateTime > 1s) { sender->rateTime = now; sender->packets = 0; }
    if (++sender->packets > 650) return;
    std::memcpy(&sender->punchPort, bytes, 2);
    if (length != 8) return;
    sockaddr_in to{};
    std::memcpy(&to.sin_addr.s_addr, bytes + 2, 4);
    std::memcpy(&to.sin_port, bytes + 6, 2);
    for (const auto& target : room->players) {
        if (!target.id || &target == sender || target.address.sin_addr.s_addr != to.sin_addr.s_addr ||
            (target.address.sin_port != to.sin_port && target.punchPort != to.sin_port)) continue;
        const auto* targetPort = reinterpret_cast<const uint8_t*>(&target.address.sin_port);
        const auto internal = target.punchPort ? target.punchPort : target.address.sin_port;
        const auto* internalPort = reinterpret_cast<const uint8_t*>(&internal);
        Bytes reply(internalPort, internalPort + 2);
        reply.insert(reply.end(), targetPort, targetPort + 2);
        reply.insert(reply.end(), bytes + 2, bytes + 6);
        udp.send(from, reply);
        reply.assign(bytes, bytes + 2);
        const auto* senderPort = reinterpret_cast<const uint8_t*>(&from.sin_port);
        reply.insert(reply.end(), senderPort, senderPort + 2);
        const auto* senderIP = reinterpret_cast<const uint8_t*>(&from.sin_addr.s_addr);
        reply.insert(reply.end(), senderIP, senderIP + 4);
        udp.send(target.address, reply);
        return;
    }
}

void relayPacket(Udp& udp, std::map<std::string, Room>& rooms, const sockaddr_in& from, Reader in,
                 bool localHostOnly) {
    const auto now = Clock::now();
    if (in.type() == Hello) {
        const auto id = in.n(8);
        auto code = in.string(8);
        auto name = in.string(24);
        auto fingerprint = in.string(64);
        auto colors = in.palettes();
        if (!id || !in.done() || name.empty() || fingerprint.size() != 64 || (!code.empty() && !roomCode(code))) return;
        for (auto& [key, room] : rooms) {
            for (auto& member : room.players) {
                if (member.id == id && same(member.address, from)) {
                    member.last = now;
                    broadcast(udp, room);
                    return;
                }
            }
        }
        if (code.empty()) {
            if (localHostOnly && (!loopbackAddress(from) || !rooms.empty())) return;
            if (rooms.size() >= lobbyLimit) { sendError(udp, from, id, "The lobby server is full."); return; }
            do {
                code.clear();
                auto random = randomNumber();
                for (int i = 0; i < 8; ++i) { code += alphabet[random & 31]; random >>= 5; }
            } while (rooms.contains(code));
            Room room;
            room.code = code;
            room.fingerprint = fingerprint;
            room.cookie = randomNumber();
            rooms.emplace(code, std::move(room));
        }
        const auto found = rooms.find(code);
        if (found == rooms.end()) { sendError(udp, from, id, "Room code not found."); return; }
        auto& room = found->second;
        if (room.active) { sendError(udp, from, id, "A match is already in progress."); return; }
        if (room.fingerprint != fingerprint) {
            sendError(udp, from, id, "The room uses a different language, ROM, or Genesis core build.");
            return;
        }
        const auto slot = std::ranges::find_if(room.players, [](const Peer& p) { return !p.id; });
        if (slot == room.players.end()) { sendError(udp, from, id, "This room already has four players."); return; }
        if (std::ranges::any_of(room.players, [&](const Peer& p) { return p.name == name && p.id; })) {
            sendError(udp, from, id, "That username is already in use in this room.");
            return;
        }
        *slot = Peer{.address = from, .id = id, .name = std::move(name), .palettes = colors,
                     .appearance = ++room.appearance, .last = now};
        broadcast(udp, room);
        return;
    }
    const auto id = in.n(8);
    const auto code = in.string(8);
    const auto found = rooms.find(code);
    if (!in.valid || found == rooms.end()) return;
    auto& room = found->second;
    const auto slot = std::ranges::find_if(room.players, [&](const Peer& peer) {
        return peer.id == id && id && same(peer.address, from);
    });
    if (slot == room.players.end()) return;
    if (now - slot->rateTime > 1s) { slot->rateTime = now; slot->packets = 0; }
    if (++slot->packets > 650) return;
    const auto sender = static_cast<unsigned>(slot - room.players.begin());
    if (in.type() == Gameplay) {
        const auto target = in.n();
        const auto match = in.n(4);
        if (!in.valid || !room.active || match != room.match || target >= 4 || target == sender ||
            !room.players[target].id || in.pos >= in.len) return;
        Packet packet(Forward);
        packet.n(room.cookie, 8);
        packet.n(match, 4);
        packet.n(sender);
        packet.bytes.insert(packet.bytes.end(), in.data + in.pos, in.data + in.len);
        udp.send(room.players[target].address, packet.bytes);
        return;
    }
    if (in.type() == Ping) {
        const auto ack = in.n(4);
        std::array<uint32_t, 4> paletteAcks{};
        for (auto& stamp : paletteAcks) stamp = static_cast<uint32_t>(in.n(4));
        if (in.done()) {
            slot->chatAck = static_cast<uint32_t>(std::clamp<uint64_t>(ack, slot->chatAck, room.sequence));
            for (size_t i = 0; i < paletteAcks.size(); ++i) {
                if (paletteAcks[i] == room.players[i].appearance) slot->paletteAcks[i] = paletteAcks[i];
            }
            slot->last = now;
        }
        return;
    }
    const auto request = in.n(8);
    if (!in.valid || request <= slot->seenRequest) return;
    switch (in.type()) {
    case Ready:
        if (!in.done()) return;
        if (!room.active) slot->ready = !slot->ready;
        break;
    case Start: {
        if (!in.done()) return;
        const auto count = std::ranges::count_if(room.players, [](const Peer& p) { return p.id != 0; });
        if (!sender && !room.active && count >= 2 &&
            std::ranges::all_of(room.players, [](const Peer& p) { return !p.id || p.ready; })) {
            room.active = true;
            ++room.match;
            room.started = now + 1200ms;
        }
        break;
    }
    case End:
        if (!in.done()) return;
        if (room.active) room.stop();
        break;
    case Say: {
        auto body = in.string(220);
        if (!in.done() || body.empty()) return;
        room.chat.push_back(ChatLine{++room.sequence, slot->name, std::move(body)});
        if (room.chat.size() > 48) room.chat.pop_front();
        break;
    }
    case Appearance: {
        const auto colors = in.palettes();
        if (!in.done()) return;
        if (!room.active && colors != slot->palettes) {
            slot->palettes = colors;
            slot->appearance = ++room.appearance;
            slot->ready = false;
        }
        break;
    }
    case Leave:
        if (!in.done()) return;
        if (room.active) room.stop();
        *slot = {};
        if (sender == 0) {
            for (const auto& p : room.players)
                if (p.id) sendError(udp, p.address, p.id, "The host closed the room.");
            rooms.erase(found);
        } else broadcast(udp, room);
        return;
    default: return;
    }
    slot->seenRequest = request;
    slot->last = now;
    broadcast(udp, room);
}

struct RelayServer {
    Udp udp;
    std::map<std::string, Room> rooms;
    Clock::time_point last = Clock::now();
    std::unique_ptr<NatTraversal> nat;

    void tick() {
        if (nat) nat->tick();
        std::array<uint8_t, wireLimit> data{};
        for (int i = 0; i < 1024; ++i) {
            sockaddr_in from{};
            const int size = udp.read(data, from);
            if (size <= 0) break;
            Reader packet{data.data(), static_cast<size_t>(size)};
            if (packet.header()) relayPacket(udp, rooms, from, packet, nat != nullptr);
            else if (nat && nat->receive({from.sin_addr.s_addr, ntohs(from.sin_port)},
                         {data.data(), static_cast<size_t>(size)})) continue;
            else if (size >= 80 && data[0] == 'M' && data[1] == 'L' &&
                     (data[2] == 1 || data[2] == 2) && data[3] == Hello) {
                Packet response(Error);
                response.bytes[2] = data[2];
                response.n(packet.n(8), 8);
                response.string("This lobby uses a newer Makyou Toususen launcher build. Update your launcher.");
                udp.send(from, response.bytes);
            }
            else autopunch(udp, rooms, from, data.data(), static_cast<size_t>(size));
        }
        const auto now = Clock::now();
        if (now - last >= 180ms) {
            last = now;
            for (auto it = rooms.begin(); it != rooms.end();) {
                auto& room = it->second;
                if (now - room.players[0].last > 9s) {
                    for (const auto& p : room.players)
                        if (p.id) sendError(udp, p.address, p.id, "The lobby host disconnected.");
                    it = rooms.erase(it);
                    continue;
                }
                for (auto& p : room.players) {
                    if (p.id && now - p.last > 9s) {
                        p = {};
                        if (room.active) room.stop();
                    }
                }
                broadcast(udp, room);
                ++it;
            }
        }
    }
};
}

int runRelay(uint16_t port, bool localOnly) {
    RelayServer relay;
    relay.udp.open(port, localOnly);
    std::printf("Makyou Toususen lobby relay listening on IPv4 UDP %u\n", relay.udp.port);
    while (true) {
        relay.tick();
        Sleep(2);
    }
}

struct HostedRelay::Impl {
    RelayServer relay;
    std::vector<std::uint32_t> local;
};

HostedRelay::HostedRelay() = default;
HostedRelay::~HostedRelay() = default;

std::uint16_t HostedRelay::open(NatOptions options) {
    auto next = std::make_unique<Impl>();
    auto& relay = next->relay;
    relay.udp.open(0, false);
    next->local = NatTraversal::local_interfaces();
    relay.nat = std::make_unique<NatTraversal>(relay.udp.port,
        [&relay](NetworkEndpoint endpoint, std::span<const std::uint8_t> bytes) {
            return relay.udp.send(toSocketAddress(endpoint), bytes);
        }, [](NetworkEndpoint) {}, std::move(options));
    const auto port = relay.udp.port;
    impl = std::move(next);
    return port;
}

void HostedRelay::tick() { if (impl) impl->relay.tick(); }
void HostedRelay::close() { impl.reset(); }
bool HostedRelay::running() const { return impl != nullptr; }
bool HostedRelay::discovering() const { return impl && impl->relay.nat->info().searching; }
std::optional<RoomInvite> HostedRelay::invite(std::string_view code, bool english) const {
    if (!impl || discovering()) return std::nullopt;
    const auto mapping = impl->relay.nat->info();
    return RoomInvite::makeAutomatic(code, english, mapping.public_endpoint, impl->relay.udp.port, impl->local);
}

struct Lobby::Impl {
    struct Route {
        sockaddr_in advertised{}, candidate{}, verified{};
        Time directAt{};
    };
    Udp udp;
    sockaddr_in server{};
    std::vector<sockaddr_in> joinCandidates;
    std::string joinError;
    std::unique_ptr<NatTraversal> nat;
    RoomView view;
    std::string status, desiredRoom, name, fingerprint;
    PlayerPalettes desiredPalettes{};
    bool appearancePending = false;
    uint64_t id = 0, cookie = 0, nextRequest = 0;
    uint32_t revision = 0, chatAck = 0, pendingMatch = 0;
    Time lastServer{}, lastSend{}, lastPunch{}, matchesAt{};
    std::array<Route, 4> routes{};
    struct AppearanceCache { uint32_t stamp = 0; PlayerPalettes colors{}; };
    std::array<AppearanceCache, 4> appearances{};
    std::array<uint32_t, 4> expectedAppearances{};
    std::deque<std::pair<uint64_t, Packet>> requests;
    std::deque<std::pair<uint8_t, Bytes>> game;
    std::map<uint32_t, ChatLine> pendingChat;

    void addCandidate(NetworkEndpoint endpoint) {
        const auto address = toSocketAddress(endpoint);
        if (endpoint && joinCandidates.size() < 12 &&
            std::ranges::none_of(joinCandidates, [&](const auto& entry) { return same(address, entry); }))
            joinCandidates.push_back(address);
    }

    Packet serverPacket(Type type) const {
        Packet packet(type);
        packet.n(id, 8);
        packet.string(view.code);
        return packet;
    }
    Packet peerPacket(Type type) const {
        Packet packet(type);
        packet.n(cookie, 8);
        packet.n(type == Punch || type == PunchAck ? 0 : view.match, 4);
        packet.n(view.self);
        return packet;
    }
    void reset(std::string message = {}) {
        nat.reset();
        joinCandidates.clear();
        joinError.clear();
        server = {};
        udp.close();
        view = {};
        status = std::move(message);
        desiredPalettes = {};
        appearancePending = false;
        revision = chatAck = pendingMatch = 0;
        id = cookie = nextRequest = 0;
        lastSend = lastPunch = matchesAt = {};
        routes = {};
        appearances = {};
        expectedAppearances = {};
        requests.clear();
        game.clear();
        pendingChat.clear();
    }
    bool request(Type type, const std::string& body = {}) {
        if (view.self < 0 || requests.size() >= 16) return false;
        auto packet = serverPacket(type);
        packet.n(++nextRequest, 8);
        if (type == Say) packet.string(body);
        if (type == Appearance) packet.palettes(desiredPalettes);
        if (requests.empty()) udp.send(server, packet.bytes);
        requests.emplace_back(nextRequest, std::move(packet));
        return true;
    }
    void updateSnapshot(Reader in, Time now) {
        if (in.n(8) != id) return;
        const auto nextCookie = in.n(8);
        const auto ack = in.n(8);
        const auto stamp = static_cast<uint32_t>(in.n(4));
        const auto self = in.n();
        const auto match = static_cast<uint32_t>(in.n(4));
        const bool running = in.n() != 0;
        const auto wait = in.n(2);
        const auto oldest = static_cast<uint32_t>(in.n(4));
        auto code = in.string(8);
        std::array<Member, 4> players;
        std::array<sockaddr_in, 4> addresses{};
        std::array<uint32_t, 4> expected{};
        for (size_t i = 0; i < players.size(); ++i) {
            players[i].name = in.string(24);
            players[i].ready = in.n() != 0;
            addresses[i] = in.address();
            expected[i] = static_cast<uint32_t>(in.n(4));
        }
        if (!in.done() || self >= 4 || !oldest || !roomCode(code) || stamp <= revision ||
            (cookie && cookie != nextCookie) || (!desiredRoom.empty() && code != desiredRoom)) return;
        lastServer = now;
        revision = stamp;
        cookie = nextCookie;
        view.self = static_cast<int>(self);
        view.code = std::move(code);
        expectedAppearances = expected;
        bool palettesReady = true;
        for (size_t i = 0; i < expected.size(); ++i) {
            if (expected[i] && expected[i] == appearances[i].stamp) players[i].palettes = appearances[i].colors;
            else if (expected[i]) {
                players[i].palettesReady = false;
                palettesReady = false;
            }
        }
        if (!running) {
            view.active = false;
            game.clear();
        } else if (pendingMatch != match) {
            view.active = false;
            game.clear();
            pendingMatch = match;
            matchesAt = now + std::chrono::milliseconds(wait);
        }
        if (running && palettesReady && now >= matchesAt) {
            view.match = match;
            view.active = true;
        }
        view.starting = running && !view.active;
        chatAck = std::max(chatAck, oldest - 1);
        std::erase_if(pendingChat, [&](const auto& line) { return line.first <= chatAck; });
        drainChat();
        for (size_t i = 0; i < routes.size(); ++i) {
            if (!same(addresses[i], routes[i].advertised)) {
                routes[i] = {};
                routes[i].advertised = addresses[i];
            }
            players[i].direct = routes[i].verified.sin_port && now - routes[i].directAt < 1800ms;
        }
        view.players = std::move(players);
        while (!requests.empty() && requests.front().first <= ack) requests.pop_front();
        status.clear();
    }
    void drainChat() {
        while (true) {
            const auto entry = pendingChat.find(chatAck + 1);
            if (entry == pendingChat.end()) break;
            ++chatAck;
            view.chat.push_back(std::move(entry->second));
            pendingChat.erase(entry);
        }
        if (view.chat.size() > 150) view.chat.erase(view.chat.begin(), view.chat.end() - 150);
    }
    void receive(const sockaddr_in& from, Reader in, Time now) {
        const bool fromServer = same(from, server);
        if (!in.header()) {
            if (nat && nat->receive({from.sin_addr.s_addr, ntohs(from.sin_port)}, {in.data, in.len})) return;
            if (!fromServer || in.len != 8) return;
            // Autopunch reports the peer's mapped UDP port and IPv4 address.
            sockaddr_in address{};
            address.sin_family = AF_INET;
            std::memcpy(&address.sin_port, in.data + 2, 2);
            std::memcpy(&address.sin_addr.s_addr, in.data + 4, 4);
            for (auto& route : routes)
                if (same(route.advertised, address)) route.candidate = address;
            return;
        }
        const bool joinReply = !server.sin_port && std::ranges::any_of(joinCandidates,
            [&](const auto& candidate) { return same(from, candidate); });
        switch (in.type()) {
        case Error:
            if ((fromServer || joinReply) && in.n(8) == id) {
                const auto message = in.string(150);
                if (in.done()) {
                    if (joinReply) {
                        if (joinError.empty() || message != "Room code not found.") joinError = message;
                    } else reset(message);
                }
            }
            return;
        case Snapshot:
            if (fromServer || joinReply) {
                updateSnapshot(in, now);
                if (joinReply && view.self >= 0) {
                    server = from;
                    nat.reset();
                    joinCandidates.clear();
                    joinError.clear();
                }
            }
            return;
        case Swatches:
            if (fromServer && cookie && in.n(8) == id && in.n(8) == cookie) {
                const auto slot = in.n();
                const auto stamp = static_cast<uint32_t>(in.n(4));
                const auto colors = in.palettes();
                if (in.done() && slot < appearances.size() && stamp > appearances[slot].stamp) {
                    appearances[slot] = {stamp, colors};
                    if (stamp == expectedAppearances[slot]) {
                        view.players[slot].palettes = colors;
                        view.players[slot].palettesReady = true;
                    }
                }
            }
            return;
        case Line:
            if (fromServer && in.n(8) == id) {
                const auto sequence = static_cast<uint32_t>(in.n(4));
                auto sender = in.string(24);
                auto text = in.string(220);
                if (in.done() && sequence > chatAck && sequence - chatAck <= 150)
                    pendingChat.try_emplace(sequence, ChatLine{sequence, std::move(sender), std::move(text)});
                drainChat();
            }
            return;
        default: break;
        }
        if (!cookie || in.n(8) != cookie) return;
        const auto match = in.n(4);
        const auto peer = in.n();
        if (!in.valid || peer >= 4 || peer == view.self || view.players[peer].name.empty()) return;
        auto& route = routes[peer];
        const bool peerIP = from.sin_addr.s_addr == route.advertised.sin_addr.s_addr;
        if (!fromServer && peerIP && !match && in.done()) {
            if (in.type() == Punch) udp.send(from, peerPacket(PunchAck).bytes);
            if (in.type() == Punch || in.type() == PunchAck) {
                route.verified = from;
                route.directAt = now;
                view.players[peer].direct = true;
            }
            return;
        }
        if (!view.active || view.match != match || in.pos >= in.len) return;
        if ((fromServer && in.type() == Forward) ||
            (!fromServer && peerIP && in.type() == Gameplay)) {
            if (!fromServer) {
                route.verified = from;
                route.directAt = now;
            }
            if (game.size() < 384) game.emplace_back(static_cast<uint8_t>(peer), Bytes(in.data + in.pos, in.data + in.len));
        }
    }
    void tick() {
        if (!id) return;
        if (nat) nat->tick();
        const auto now = Clock::now();
        std::array<uint8_t, wireLimit> bytes{};
        for (int i = 0; i < 512 && id; ++i) {
            sockaddr_in address{};
            const int size = udp.read(bytes, address);
            if (size <= 0) break;
            receive(address, Reader{bytes.data(), static_cast<size_t>(size)}, now);
        }
        if (!id) return;
        if (now - lastServer > 9s) {
            if (!joinError.empty()) reset(joinError);
            else if (!server.sin_port) reset("The host did not respond. Ask for a fresh code and check that their room is open.");
            else reset(view.self >= 0 ? "Lost contact with the lobby server." :
                "No reply from the lobby server. Check its address and UDP port.");
            return;
        }
        if (appearancePending && !view.active && request(Appearance)) appearancePending = false;
        if (now - lastSend >= 220ms) {
            lastSend = now;
            if (view.self < 0) {
                Packet hello(Hello);
                hello.n(id, 8);
                hello.string(desiredRoom);
                hello.string(name);
                hello.string(fingerprint);
                hello.palettes(desiredPalettes);
                if (server.sin_port) udp.send(server, hello.bytes);
                else for (const auto& candidate : joinCandidates) udp.send(candidate, hello.bytes);
                return;
            }
            auto ping = serverPacket(Ping);
            ping.n(chatAck, 4);
            for (const auto& cached : appearances) ping.n(cached.stamp, 4);
            udp.send(server, ping.bytes);
            if (!requests.empty()) udp.send(server, requests.front().second.bytes);
        }
        if (view.self >= 0 && now - lastPunch >= 650ms) {
            lastPunch = now;
            const Bytes local{static_cast<uint8_t>(udp.port >> 8), static_cast<uint8_t>(udp.port & 255)};
            udp.send(server, local);
            for (size_t i = 0; i < routes.size(); ++i) {
                auto& route = routes[i];
                if (static_cast<int>(i) == view.self || !route.advertised.sin_port ||
                    (loopbackAddress(route.advertised) && !loopbackAddress(server))) continue;
                Bytes query = local;
                const auto* ip = reinterpret_cast<const uint8_t*>(&route.advertised.sin_addr.s_addr);
                const auto* port = reinterpret_cast<const uint8_t*>(&route.advertised.sin_port);
                query.insert(query.end(), ip, ip + 4);
                query.insert(query.end(), port, port + 2);
                udp.send(server, query);
                auto punch = peerPacket(Punch);
                udp.send(route.candidate, punch.bytes);
                if (route.verified.sin_port && !same(route.verified, route.candidate))
                    udp.send(route.verified, punch.bytes);
            }
        }
    }
    void sendGame(uint8_t target, const char* data, int count) {
        if (!view.active || target >= 4 || count <= 0 || count > static_cast<int>(wireLimit - 28)) return;
        auto& route = routes[target];
        const bool direct = route.verified.sin_port && Clock::now() - route.directAt < 1800ms;
        auto packet = direct ? peerPacket(Gameplay) : serverPacket(Gameplay);
        if (!direct) {
            packet.n(target);
            packet.n(view.match, 4);
        }
        packet.bytes.insert(packet.bytes.end(), data, data + count);
        udp.send(direct ? route.verified : server, packet.bytes);
    }
};

Lobby::Lobby() : impl(std::make_unique<Impl>()) {}
Lobby::~Lobby() = default;
void Lobby::prepare(const std::string& name, const std::string& code, const std::string& fingerprint,
                    const PlayerPalettes& palettes) {
    if (name.empty() || name.size() > 24 || std::ranges::any_of(name, [](unsigned char c) { return c < 32 || c == 127; }))
        throw std::runtime_error("Enter a username up to 24 bytes.");
    if (!code.empty() && !roomCode(code)) throw std::runtime_error("Enter the eight-character room code.");
    if (!validPalettes(palettes)) throw std::runtime_error("Correct the custom fighter colors before joining.");
    leave();
    impl->udp.open(0, false);
    impl->id = randomNumber();
    impl->name = name;
    impl->desiredRoom = code;
    impl->fingerprint = fingerprint;
    impl->desiredPalettes = palettes;
    impl->lastServer = Clock::now();
}

void Lobby::connect(const std::string& server, const std::string& name, const std::string& code,
                    const std::string& fingerprint, const PlayerPalettes& palettes) {
    prepare(name, code, fingerprint, palettes);
    try { impl->server = lookup(server); }
    catch (...) { impl->reset(); throw; }
    impl->status = "Connecting to the lobby server...";
    tick();
}

void Lobby::connect(const RoomInvite& invite, const std::string& name, const std::string& fingerprint,
                    const PlayerPalettes& palettes, NatOptions options) {
    if (!invite.automatic()) {
        connect(invite.relay, name, invite.code, fingerprint, palettes);
        return;
    }
    prepare(name, invite.code, fingerprint, palettes);
    try {
        bool onLocalNetwork = false;
        for (auto address : invite.localAddresses) {
            if (!NatTraversal::same_lan(address)) continue;
            impl->addCandidate({address, invite.localPort});
            onLocalNetwork = true;
        }
        if (invite.publicEndpoint) {
            impl->addCandidate(invite.publicEndpoint);
            auto& connection = *impl;
            options.stun.clear(); // Only the host needs a public address for the invitation.
            impl->nat = std::make_unique<NatTraversal>(impl->udp.port,
                [&connection](NetworkEndpoint endpoint, std::span<const std::uint8_t> bytes) {
                    return connection.udp.send(toSocketAddress(endpoint), bytes);
                }, [&connection](NetworkEndpoint endpoint) { connection.addCandidate(endpoint); }, std::move(options));
            impl->nat->target(invite.publicEndpoint, invite.localPort);
        } else if (!onLocalNetwork) {
            throw std::runtime_error("This code is for a local network. Join the host's network and try again.");
        }
    } catch (...) { impl->reset(); throw; }
    impl->status = "Connecting to the host...";
    tick();
}
void Lobby::tick() { impl->tick(); }
void Lobby::leave() {
    if (impl->view.self >= 0) {
        auto packet = impl->serverPacket(Leave);
        packet.n(++impl->nextRequest, 8);
        for (int i = 0; i < 3; ++i) impl->udp.send(impl->server, packet.bytes);
    }
    impl->reset();
}
void Lobby::ready() { impl->request(Ready); }
void Lobby::start() { impl->request(Start); }
void Lobby::end() { impl->request(End); }
void Lobby::say(const std::string& text) {
    if (!text.empty() && text.size() <= 220 &&
        std::ranges::none_of(text, [](unsigned char c) { return c < 32 || c == 127; }))
        impl->request(Say, text);
}
void Lobby::setPalettes(const PlayerPalettes& palettes) {
    if (!connected() || impl->desiredPalettes == palettes || !validPalettes(palettes)) return;
    impl->desiredPalettes = palettes;
    impl->appearancePending = true;
}
const RoomView& Lobby::view() const { return impl->view; }
const std::string& Lobby::message() const { return impl->status; }
bool Lobby::connected() const { return impl->id != 0; }

struct Rollback::Impl {
    Core& core;
    Lobby::Impl& net;
    GekkoSession* session = nullptr;
    GekkoNetAdapter adapter{send, receive, std::free};
    int local = -1, count = 0;
    std::array<uint8_t, 4> slots{};
    unsigned advanced = 0;
    bool synced = false;
    std::vector<GekkoNetResult*> received;
    static Impl* active;

    Impl(Core& core, Lobby::Impl& net) : core(core), net(net) {}
    ~Impl() {
        if (session) gekko_destroy(&session);
        if (active == this) active = nullptr;
    }
    static void send(GekkoNetAddress* address, const char* data, int length) {
        if (active && address->size == 1) active->net.sendGame(*static_cast<uint8_t*>(address->data), data, length);
    }
    static GekkoNetResult** receive(int* count) {
        auto& instance = *active;
        instance.received.clear();
        for (const auto& [slot, payload] : instance.net.game) {
            auto* entry = static_cast<GekkoNetResult*>(std::malloc(sizeof(GekkoNetResult)));
            auto* addr = static_cast<uint8_t*>(std::malloc(1));
            auto* data = std::malloc(payload.size());
            if (!entry || !addr || !data) {
                std::free(entry); std::free(addr); std::free(data);
                continue;
            }
            *addr = slot;
            std::memcpy(data, payload.data(), payload.size());
            *entry = {{addr, 1}, static_cast<unsigned>(payload.size()), data};
            instance.received.push_back(entry);
        }
        instance.net.game.clear();
        *count = static_cast<int>(instance.received.size());
        return instance.received.data();
    }
};
Rollback::Impl* Rollback::Impl::active = nullptr;

Rollback::Rollback(Core& core, Lobby& lobby) : impl(std::make_unique<Impl>(core, *lobby.impl)) {
    auto& r = *impl;
    if (!core.stateSize() || core.stateSize() > 4 * 1024 * 1024 ||
        !gekko_create(&r.session, GekkoGameSession))
        throw std::runtime_error("Could not initialize the GekkoNet rollback session.");
    for (uint8_t slot = 0; slot < 4; ++slot)
        if (!lobby.view().players[slot].name.empty()) r.slots[r.count++] = slot;
    GekkoConfig config{};
    config.num_players = static_cast<unsigned char>(r.count);
    config.max_input_prediction_window = 9;
    config.input_size = sizeof(uint16_t);
    config.state_size = static_cast<unsigned>(core.stateSize());
    config.desync_detection = true;
    gekko_start(r.session, &config);
    gekko_set_disconnect_timeout(r.session, 9000);
    Impl::active = &r;
    gekko_net_adapter_set(r.session, &r.adapter);
    for (int i = 0; i < r.count; ++i) {
        if (r.slots[i] == lobby.view().self) {
            r.local = gekko_add_actor(r.session, GekkoLocalPlayer, nullptr);
            if (r.local >= 0) gekko_set_local_delay(r.session, r.local, 2);
        } else {
            GekkoNetAddress address{&r.slots[i], 1};
            if (gekko_add_actor(r.session, GekkoRemotePlayer, &address) < 0)
                throw std::runtime_error("Could not add a rollback peer.");
        }
    }
    if (r.local < 0) throw std::runtime_error("No local player in the rollback session.");
}

Rollback::~Rollback() = default;

bool Rollback::frame(uint16_t input, bool show, bool sound) {
    auto& r = *impl;
    gekko_network_poll(r.session);
    gekko_add_local_input(r.session, r.local, &input);
    int count = 0;
    auto** notifications = gekko_session_events(r.session, &count);
    for (int i = 0; i < count; ++i) {
        const auto& event = *notifications[i];
        if (event.type == GekkoSessionStarted) r.synced = true;
        if (event.type == GekkoPlayerDisconnected) throw std::runtime_error("A rollback peer disconnected.");
        if (event.type == GekkoDesyncDetected)
            throw std::runtime_error("Desync detected at frame " + std::to_string(event.data.desynced.frame) + ".");
    }
    auto** events = gekko_update_session(r.session, &count);
    int finalAdvance = -1;
    for (int i = 0; i < count; ++i)
        if (events[i]->type == GekkoAdvanceEvent) finalAdvance = i;
    for (int i = 0; i < count; ++i) {
        const auto& event = *events[i];
        switch (event.type) {
        case GekkoSaveEvent: {
            const auto size = static_cast<unsigned>(r.core.stateSize());
            std::memset(event.data.save.state, 0, size);
            if (!r.core.save(event.data.save.state, size)) throw std::runtime_error("Could not save a rollback state.");
            *event.data.save.state_len = size;
            *event.data.save.checksum = r.core.syncChecksum();
            break;
        }
        case GekkoLoadEvent:
            if (!r.core.load(event.data.load.state, event.data.load.state_len))
                throw std::runtime_error("Could not restore a rollback state.");
            break;
        case GekkoAdvanceEvent: {
            Buttons inputs{};
            for (int j = 0; j < r.count; ++j)
                std::memcpy(&inputs[r.slots[j]], event.data.adv.inputs + j * sizeof(uint16_t), sizeof(uint16_t));
            r.core.frame(inputs, show && i == finalAdvance, sound && i == finalAdvance && !event.data.adv.rolling_back);
            if (!event.data.adv.rolling_back) ++r.advanced;
            break;
        }
        default: break;
        }
    }
    return finalAdvance >= 0;
}
std::string Rollback::status() const { return impl->synced ? "Online match" : "Synchronizing players..."; }
unsigned Rollback::rollbacks() const {
    GekkoRollbackStats stats{};
    gekko_rollback_stats(impl->session, &stats);
    return stats.total_count;
}
unsigned Rollback::frames() const { return impl->advanced; }
float Rollback::framesAhead() const { return gekko_frames_ahead(impl->session); }
