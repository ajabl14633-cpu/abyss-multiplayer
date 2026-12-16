#include "lan_transport.hpp"
#include "position_store.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <WinSock2.h>
#include <WS2tcpip.h>
#include <Windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#pragma comment(lib, "ws2_32.lib")

namespace abyss {
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::uint32_t WireMagic = 0x53594241u;
constexpr std::uint16_t DefaultLanDiscoveryPort = 27056;
constexpr std::size_t MaxChunkPayload = 1280;
constexpr auto PeerTimeout = std::chrono::seconds(10);
constexpr auto HeartbeatInterval = std::chrono::milliseconds(500);
constexpr auto ReliableRetryInterval = std::chrono::milliseconds(80);

enum class WireType : std::uint8_t {
    hello = 1,
    welcome = 2,
    reject = 3,
    ping = 4,
    pong = 5,
    bye = 6,
    unreliable = 10,
    reliable_chunk = 11,
    reliable_ack = 12,
    lan_probe = 20,
    lan_reply = 21
};

struct Endpoint {
    std::uint32_t ip_be{};
    std::uint16_t port_be{};
    bool operator==(const Endpoint& o) const noexcept { return ip_be == o.ip_be && port_be == o.port_be; }
    sockaddr_in to_sockaddr() const noexcept {
        sockaddr_in sa{};
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = ip_be;
        sa.sin_port = port_be;
        return sa;
    }
    static Endpoint from_sockaddr(const sockaddr_in& sa) noexcept {
        return {sa.sin_addr.s_addr, sa.sin_port};
    }
    std::string to_string() const {
        char buf[64]{};
        in_addr a{};
        a.s_addr = ip_be;
        inet_ntop(AF_INET, &a, buf, sizeof(buf));
        return std::string(buf) + ":" + std::to_string(ntohs(port_be));
    }
};

struct OutboundReliable {
    std::uint32_t msg_id{};
    std::uint16_t chunk_index{};
    std::uint16_t total_chunks{};
    std::vector<std::uint8_t> packet;
    Clock::time_point next_send{};
};

struct InboundAssembly {
    std::uint16_t total_chunks{};
    std::uint16_t received_chunks{};
    Clock::time_point created{};
    std::vector<std::vector<std::uint8_t>> chunks;
};

struct PeerLink {
    PeerId peer{};
    Endpoint ep{};
    std::wstring name;
    bool ready{};
    Clock::time_point last_seen{};
    Clock::time_point next_ping{};
    std::uint32_t next_out_msg_id{1};
    std::deque<OutboundReliable> out_queue;
    std::map<std::uint32_t, InboundAssembly> in_assemblies;
    std::deque<std::uint32_t> recent_completed;
};

std::wstring utf8_to_wide(std::string_view s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<std::size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

std::string wide_to_utf8(std::wstring_view w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<std::size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

std::filesystem::path mod_directory() {
    HMODULE hm = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&mod_directory), &hm);
    wchar_t path[MAX_PATH]{};
    if (hm && GetModuleFileNameW(hm, path, MAX_PATH)) {
        std::filesystem::path p(path);
        if (p.parent_path().filename() == L"dlls") return p.parent_path().parent_path();
        return p.parent_path();
    }
    return std::filesystem::current_path();
}

std::uint64_t generate_local_peer_id() {
    std::random_device rd;
    std::mt19937_64 gen(rd());
    std::uint64_t id = 0;
    while (id < 1000000000ULL) {
        id = (gen() & 0x000FFFFFFFFFFFFFULL) | 0x0110000100000000ULL;
    }
    return id;
}

std::string generate_local_code() {
    static constexpr char chars[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<std::size_t> dist(0, sizeof(chars) - 2);
    std::string code(6, 'A');
    for (char& c : code) c = chars[dist(gen)];
    return code;
}

} // namespace

struct LanTransport::Impl {

    explicit Impl(void (*logger)(const char*)) : log_fn_(logger) {
        config_path_ = mod_directory() / L"network_config.ini";
        load_or_init_config();
    }

    ~Impl() {
        close_session();
        if (sock_ != INVALID_SOCKET) {
            closesocket(sock_);
            sock_ = INVALID_SOCKET;
        }
        if (lan_sock_ != INVALID_SOCKET) {
            closesocket(lan_sock_);
            lan_sock_ = INVALID_SOCKET;
        }
        if (wsa_ready_) {
            WSACleanup();
            wsa_ready_ = false;
        }
    }

    void log(const char* text) {
        if (text && log_fn_) log_fn_(text);
    }

    void log_str(const std::string& s) { log(s.c_str()); }

    void load_or_init_config() {
        wchar_t buf[256]{};
        local_bind_port_ = static_cast<std::uint16_t>(
            GetPrivateProfileIntW(L"Network", L"LocalPort", 0, config_path_.c_str()));

        GetPrivateProfileStringW(L"Player", L"PlayerId", L"", buf, 256, config_path_.c_str());
        std::string id_str = wide_to_utf8(buf);
        if (!id_str.empty()) local_id_ = std::strtoull(id_str.c_str(), nullptr, 10);
        if (!local_id_) local_id_ = generate_local_peer_id();

        GetPrivateProfileStringW(L"Player", L"PlayerName", L"", buf, 256, config_path_.c_str());
        std::string name_str = wide_to_utf8(buf);
        if (name_str.empty()) name_str = "Delver_" + std::to_string(local_id_ % 10000);
        local_name_utf8_ = name_str;
        save_config();
    }

    void save_config() const {
        WritePrivateProfileStringW(L"Network", L"LocalPort", std::to_wstring(local_bind_port_).c_str(), config_path_.c_str());
        WritePrivateProfileStringW(L"Player", L"PlayerId", std::to_wstring(local_id_).c_str(), config_path_.c_str());
        WritePrivateProfileStringW(L"Player", L"PlayerName", utf8_to_wide(local_name_utf8_).c_str(), config_path_.c_str());
    }

    bool initialize() {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (initialized_) return true;

        WSADATA wsa{};
        const int startup_result = WSAStartup(MAKEWORD(2, 2), &wsa);
        if (startup_result != 0) {
            log_str("LAN transport could not initialize Winsock: " + std::to_string(startup_result));
            return false;
        }
        wsa_ready_ = true;

        sock_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (sock_ == INVALID_SOCKET) {
            log_str("LAN transport socket creation failed: " + std::to_string(WSAGetLastError()));
            return false;
        }
        u_long nonblock = 1;
        ioctlsocket(sock_, FIONBIO, &nonblock);
        BOOL broadcast = TRUE;
        setsockopt(sock_, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&broadcast), sizeof(broadcast));

        sockaddr_in bind_addr{};
        bind_addr.sin_family = AF_INET;
        bind_addr.sin_addr.s_addr = INADDR_ANY;
        bind_addr.sin_port = htons(local_bind_port_);
        if (bind(sock_, reinterpret_cast<sockaddr*>(&bind_addr), sizeof(bind_addr)) != 0) {
            const int error = WSAGetLastError();
            closesocket(sock_);
            sock_ = INVALID_SOCKET;
            log_str("LAN transport port bind failed: " + std::to_string(error));
            return false;
        }

        sockaddr_in actual{};
        int len = sizeof(actual);
        getsockname(sock_, reinterpret_cast<sockaddr*>(&actual), &len);
        actual_port_ = ntohs(actual.sin_port);

        lan_sock_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (lan_sock_ != INVALID_SOCKET) {
            ioctlsocket(lan_sock_, FIONBIO, &nonblock);
            BOOL reuse = TRUE;
            setsockopt(lan_sock_, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));
            sockaddr_in lan_addr{};
            lan_addr.sin_family = AF_INET;
            lan_addr.sin_addr.s_addr = INADDR_ANY;
            lan_addr.sin_port = htons(DefaultLanDiscoveryPort);
            if (bind(lan_sock_, reinterpret_cast<sockaddr*>(&lan_addr), sizeof(lan_addr)) != 0) {
                closesocket(lan_sock_);
                lan_sock_ = INVALID_SOCKET;
            }
        }
        if (lan_sock_ == INVALID_SOCKET) {
            const int error = WSAGetLastError();
            closesocket(sock_);
            sock_ = INVALID_SOCKET;
            log_str("LAN discovery port bind failed: " + std::to_string(error));
            return false;
        }

        bans_ = BanStore(ban_store_root(local_id_));
        if (auto rec = bans_.load()) banned_ = std::move(*rec);

        initialized_ = true;
        log_str("Steam-free UDP transport ready on port " + std::to_string(actual_port_));
        return true;
    }

    void copy_code_to_clipboard() const {
        std::wstring wcode;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            wcode = utf8_to_wide(room_code_);
        }
        if (wcode.empty() || !OpenClipboard(nullptr)) return;
        EmptyClipboard();
        const std::size_t bytes = (wcode.size() + 1) * sizeof(wchar_t);
        HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (hMem) {
            void* ptr = GlobalLock(hMem);
            if (ptr) {
                std::memcpy(ptr, wcode.c_str(), bytes);
                GlobalUnlock(hMem);
                SetClipboardData(CF_UNICODETEXT, hMem);
            } else {
                GlobalFree(hMem);
            }
        }
        CloseClipboard();
    }

    void send_raw(const Endpoint& ep, const void* data, std::size_t len) {
        if (sock_ == INVALID_SOCKET || !ep.ip_be || !ep.port_be) return;
        const auto sa = ep.to_sockaddr();
        sendto(sock_, reinterpret_cast<const char*>(data), static_cast<int>(len), 0,
               reinterpret_cast<const sockaddr*>(&sa), sizeof(sa));
    }

    bool host_or_invite(bool show_invites, std::string_view name, bool public_lobby, bool pvp,
                        std::uint64_t server_id, Campaign campaign) {
        if (!initialize()) return false;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            if (role_ == TransportRole::host) {
                if (show_invites) {
                    // Copy room code to clipboard when Invite Friends is clicked
                }
            } else {
                if (role_ != TransportRole::idle || lobby_pending_) return false;
                if (auto rec = bans_.load()) banned_ = std::move(*rec);
                room_code_ = generate_local_code();
                lobby_name_utf8_ = name.empty() ? (local_name_utf8_ + "'s Room") : std::string(name);
                public_lobby_ = public_lobby;
                lobby_pvp_ = pvp;
                lobby_server_id_ = server_id;
                lobby_campaign_ = campaign == Campaign::hello ? Campaign::hello : Campaign::deep;
                role_ = TransportRole::host;
                log_str("Hosting room with code: " + room_code_);
            }
        }
        if (show_invites) copy_code_to_clipboard();
        return true;
    }

    bool join_by_code(std::string_view raw_input) {
        if (!initialize()) return false;
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (role_ != TransportRole::idle || lobby_pending_) return false;

        std::string input(raw_input);
        while (!input.empty() && std::isspace(static_cast<unsigned char>(input.front()))) input.erase(input.begin());
        while (!input.empty() && std::isspace(static_cast<unsigned char>(input.back()))) input.pop_back();
        std::transform(input.begin(), input.end(), input.begin(), [](unsigned char c) {
            return static_cast<char>(std::toupper(c));
        });

        if (input.size() != 6) {
            log("Room code must be exactly 6 characters.");
            return false;
        }

        room_code_ = input;
        lobby_pending_ = true;
        pending_join_deadline_ = Clock::now() + std::chrono::seconds(6);

        std::vector<std::uint8_t> lan_pkt;
        const std::uint32_t magic = WireMagic;
        lan_pkt.insert(lan_pkt.end(), reinterpret_cast<const std::uint8_t*>(&magic),
                       reinterpret_cast<const std::uint8_t*>(&magic) + 4);
        lan_pkt.push_back(static_cast<std::uint8_t>(WireType::lan_probe));
        lan_pkt.insert(lan_pkt.end(), room_code_.begin(), room_code_.end());

        sockaddr_in bcast{};
        bcast.sin_family = AF_INET;
        bcast.sin_addr.s_addr = INADDR_BROADCAST;
        bcast.sin_port = htons(DefaultLanDiscoveryPort);
        sendto(sock_, reinterpret_cast<const char*>(lan_pkt.data()), static_cast<int>(lan_pkt.size()), 0,
               reinterpret_cast<const sockaddr*>(&bcast), sizeof(bcast));

        log_str("Searching the local network for room code [" + room_code_ + "]...");
        return true;
    }

    bool browse_public_lobbies() {
        if (!initialized_ || role_ != TransportRole::idle ||
            public_search_ == PublicLobbySearch::searching || sock_ == INVALID_SOCKET) return false;
        public_search_ = PublicLobbySearch::searching;
        public_lobbies_.clear();
        public_endpoints_.clear();
        public_search_deadline_ = Clock::now() + std::chrono::seconds(1);

        std::vector<std::uint8_t> packet;
        const std::uint32_t magic = WireMagic;
        packet.insert(packet.end(), reinterpret_cast<const std::uint8_t*>(&magic),
                      reinterpret_cast<const std::uint8_t*>(&magic) + 4);
        packet.push_back(static_cast<std::uint8_t>(WireType::lan_probe));
        packet.insert(packet.end(), 6, 0);

        sockaddr_in broadcast{};
        broadcast.sin_family = AF_INET;
        broadcast.sin_addr.s_addr = INADDR_BROADCAST;
        broadcast.sin_port = htons(DefaultLanDiscoveryPort);
        const int sent = sendto(sock_, reinterpret_cast<const char*>(packet.data()),
                                static_cast<int>(packet.size()), 0,
                                reinterpret_cast<const sockaddr*>(&broadcast), sizeof(broadcast));
        if (sent != static_cast<int>(packet.size())) {
            public_search_ = PublicLobbySearch::failed;
            log_str("LAN lobby search failed: " + std::to_string(WSAGetLastError()));
            return false;
        }
        log("Searching for public rooms on the local network.");
        return true;
    }

    bool join_public_lobby(std::uint64_t lobby) {
        if (!initialized_ || role_ != TransportRole::idle || lobby_pending_) return false;
        const auto endpoint = public_endpoints_.find(lobby);
        if (endpoint == public_endpoints_.end()) return false;
        begin_dial_host(endpoint->second, lobby, {});
        return true;
    }

    void begin_dial_host(const Endpoint& host_ep, PeerId expected_host_id, const std::string& code) {
        lobby_pending_ = false;
        role_ = TransportRole::guest;
        room_code_ = code;
        host_peer_id_ = expected_host_id;
        pending_host_ep_ = host_ep;
        send_hello(host_ep);
        log_str("Connecting to host at " + host_ep.to_string() + "...");
    }

    void send_hello(const Endpoint& ep) {
        std::vector<std::uint8_t> pkt;
        const std::uint32_t magic = WireMagic;
        pkt.insert(pkt.end(), reinterpret_cast<const std::uint8_t*>(&magic),
                   reinterpret_cast<const std::uint8_t*>(&magic) + 4);
        pkt.push_back(static_cast<std::uint8_t>(WireType::hello));
        const auto* id_p = reinterpret_cast<const std::uint8_t*>(&local_id_);
        pkt.insert(pkt.end(), id_p, id_p + 8);
        const std::uint8_t nlen = static_cast<std::uint8_t>(std::min<std::size_t>(local_name_utf8_.size(), 64));
        pkt.push_back(nlen);
        pkt.insert(pkt.end(), local_name_utf8_.begin(), local_name_utf8_.begin() + nlen);
        send_raw(ep, pkt.data(), pkt.size());
    }

    void send_welcome(const Endpoint& ep) {
        std::vector<std::uint8_t> pkt;
        const std::uint32_t magic = WireMagic;
        pkt.insert(pkt.end(), reinterpret_cast<const std::uint8_t*>(&magic),
                   reinterpret_cast<const std::uint8_t*>(&magic) + 4);
        pkt.push_back(static_cast<std::uint8_t>(WireType::welcome));
        auto push64 = [&](std::uint64_t v) {
            const auto* p = reinterpret_cast<const std::uint8_t*>(&v);
            pkt.insert(pkt.end(), p, p + 8);
        };
        push64(local_id_);
        push64(lobby_server_id_);
        pkt.push_back(lobby_campaign_ == Campaign::hello ? 1 : 2);
        const std::uint8_t hlen = static_cast<std::uint8_t>(std::min<std::size_t>(local_name_utf8_.size(), 64));
        pkt.push_back(hlen);
        pkt.insert(pkt.end(), local_name_utf8_.begin(), local_name_utf8_.begin() + hlen);
        const std::uint8_t llen = static_cast<std::uint8_t>(std::min<std::size_t>(lobby_name_utf8_.size(), 120));
        pkt.push_back(llen);
        pkt.insert(pkt.end(), lobby_name_utf8_.begin(), lobby_name_utf8_.begin() + llen);
        send_raw(ep, pkt.data(), pkt.size());
    }

    void poll_sockets() {
        const auto now = Clock::now();
        if (lan_sock_ != INVALID_SOCKET && role_ == TransportRole::host) {
            std::uint8_t buf[256]{};
            sockaddr_in from{};
            int from_len = sizeof(from);
            int n = recvfrom(lan_sock_, reinterpret_cast<char*>(buf), sizeof(buf), 0,
                             reinterpret_cast<sockaddr*>(&from), &from_len);
            if (n >= 11) {
                std::uint32_t magic{};
                std::memcpy(&magic, buf, 4);
                if (magic == WireMagic && buf[4] == static_cast<std::uint8_t>(WireType::lan_probe)) {
                    const bool public_query = std::all_of(buf + 5, buf + 11,
                                                          [](std::uint8_t value) { return value == 0; });
                    const std::string qcode(reinterpret_cast<const char*>(buf + 5), 6);
                    if ((public_query && public_lobby_) || (!public_query && qcode == room_code_)) {
                        std::vector<std::uint8_t> rep;
                        rep.insert(rep.end(), reinterpret_cast<const std::uint8_t*>(&magic),
                                   reinterpret_cast<const std::uint8_t*>(&magic) + 4);
                        rep.push_back(static_cast<std::uint8_t>(WireType::lan_reply));
                        const auto* id_p = reinterpret_cast<const std::uint8_t*>(&local_id_);
                        rep.insert(rep.end(), id_p, id_p + 8);
                        const std::uint16_t port_be = htons(actual_port_);
                        rep.insert(rep.end(), reinterpret_cast<const std::uint8_t*>(&port_be),
                                   reinterpret_cast<const std::uint8_t*>(&port_be) + 2);
                        if (public_query) {
                            const auto name_length = static_cast<std::uint8_t>(
                                std::min<std::size_t>(lobby_name_utf8_.size(), 120));
                            rep.push_back(name_length);
                            rep.insert(rep.end(), lobby_name_utf8_.begin(),
                                       lobby_name_utf8_.begin() + name_length);
                            rep.push_back(static_cast<std::uint8_t>(
                                std::min<std::size_t>(peers_.size() + 1, MaxPlayers)));
                            rep.push_back(static_cast<std::uint8_t>(MaxPlayers));
                            rep.push_back(lobby_pvp_ ? 1 : 0);
                        }
                        const auto sa = Endpoint::from_sockaddr(from).to_sockaddr();
                        sendto(sock_, reinterpret_cast<const char*>(rep.data()), static_cast<int>(rep.size()), 0,
                               reinterpret_cast<const sockaddr*>(&sa), sizeof(sa));
                    }
                }
            }
        }

        std::array<std::uint8_t, 2048> buf{};
        for (int iter = 0; iter < 256; ++iter) {
            sockaddr_in from{};
            int from_len = sizeof(from);
            const int n = recvfrom(sock_, reinterpret_cast<char*>(buf.data()), static_cast<int>(buf.size()), 0,
                                   reinterpret_cast<sockaddr*>(&from), &from_len);
            if (n <= 0) break;
            const auto len = static_cast<std::size_t>(n);
            const Endpoint ep = Endpoint::from_sockaddr(from);

            if (len < 5) continue;
            std::uint32_t magic{};
            std::memcpy(&magic, buf.data(), 4);
            if (magic != WireMagic) continue;

            const auto type = static_cast<WireType>(buf[4]);
            if (type == WireType::lan_reply && len == 15 && lobby_pending_) {
                PeerId hid{};
                std::uint16_t hport_be{};
                std::memcpy(&hid, buf.data() + 5, 8);
                std::memcpy(&hport_be, buf.data() + 13, 2);
                begin_dial_host({ep.ip_be, hport_be}, hid, room_code_);
                continue;
            }
            if (type == WireType::lan_reply && public_search_ == PublicLobbySearch::searching &&
                len >= 19) {
                PeerId hid{};
                std::uint16_t hport_be{};
                std::memcpy(&hid, buf.data() + 5, 8);
                std::memcpy(&hport_be, buf.data() + 13, 2);
                const std::uint8_t name_length = buf[15];
                const std::size_t metadata = 16u + name_length;
                if (!hid || hid == local_id_ || metadata + 3 > len || !hport_be) continue;
                std::string name(reinterpret_cast<const char*>(buf.data() + 16), name_length);
                const unsigned players = buf[metadata];
                const unsigned capacity = buf[metadata + 1];
                const bool pvp = buf[metadata + 2] != 0;
                const auto existing = std::find_if(public_lobbies_.begin(), public_lobbies_.end(),
                    [hid](const PublicLobby& lobby) { return lobby.id == hid; });
                if (existing == public_lobbies_.end()) {
                    public_lobbies_.push_back({hid, utf8_to_wide(name), players, capacity, pvp});
                } else {
                    *existing = {hid, utf8_to_wide(name), players, capacity, pvp};
                }
                public_endpoints_[hid] = {ep.ip_be, hport_be};
                continue;
            }

            if (type == WireType::hello && len >= 14 && role_ == TransportRole::host) {
                PeerId gid{};
                std::memcpy(&gid, buf.data() + 5, 8);
                const std::uint8_t nlen = buf[13];
                if (!gid || gid == local_id_ || 14u + nlen > len) continue;
                if (banned_.contains(gid) || kicked_.contains(gid) || peers_.size() >= MaxGuests) {
                    std::uint8_t rej[5]{};
                    std::memcpy(rej, &magic, 4);
                    rej[4] = static_cast<std::uint8_t>(WireType::reject);
                    send_raw(ep, rej, sizeof(rej));
                    continue;
                }
                std::string gname(reinterpret_cast<const char*>(buf.data() + 14), nlen);
                auto [it, inserted] = peers_.try_emplace(gid);
                auto& link = it->second;
                link.peer = gid;
                link.ep = ep;
                link.name = utf8_to_wide(gname);
                link.last_seen = now;
                link.next_ping = now + HeartbeatInterval;
                send_welcome(ep);
                if (!link.ready) {
                    link.ready = true;
                    events_.push_back({TransportEventKind::peer_joined, gid, {}, true});
                    log_str("Player joined: " + gname);
                }
                continue;
            }

            if (type == WireType::welcome && len >= 23 && role_ == TransportRole::guest && ep == pending_host_ep_) {
                PeerId hid{};
                std::uint64_t srv_id{};
                std::memcpy(&hid, buf.data() + 5, 8);
                std::memcpy(&srv_id, buf.data() + 13, 8);
                const std::uint8_t camp = buf[21];
                const std::uint8_t hlen = buf[22];
                std::string hname = "Host";
                if (23u + hlen <= len) {
                    hname.assign(reinterpret_cast<const char*>(buf.data() + 23), hlen);
                    if (24u + hlen <= len) {
                        const std::uint8_t llen = buf[23 + hlen];
                        if (24u + hlen + llen <= len) {
                            lobby_name_utf8_.assign(reinterpret_cast<const char*>(buf.data() + 24 + hlen), llen);
                        }
                    }
                }
                host_peer_id_ = hid;
                lobby_server_id_ = srv_id;
                lobby_campaign_ = camp == 1 ? Campaign::hello : Campaign::deep;
                auto [it, inserted] = peers_.try_emplace(hid);
                auto& link = it->second;
                link.peer = hid;
                link.ep = ep;
                link.name = utf8_to_wide(hname);
                link.last_seen = now;
                link.next_ping = now + HeartbeatInterval;
                if (!link.ready) {
                    link.ready = true;
                    events_.push_back({TransportEventKind::peer_joined, hid, {}, true});
                    log_str("Connected to host " + hname);
                }
                continue;
            }

            if (type == WireType::reject && role_ == TransportRole::guest && ep == pending_host_ep_) {
                close_session_locked();
                return;
            }

            PeerLink* link = nullptr;
            for (auto& [pid, candidate] : peers_) {
                if (candidate.ep == ep) {
                    link = &candidate;
                    break;
                }
            }
            if (!link) continue;
            link->last_seen = now;

            if (type == WireType::ping) {
                std::uint8_t pong[5]{};
                std::memcpy(pong, &magic, 4);
                pong[4] = static_cast<std::uint8_t>(WireType::pong);
                send_raw(ep, pong, sizeof(pong));
            } else if (type == WireType::bye) {
                const PeerId leaving_peer = link->peer;
                if (role_ == TransportRole::guest) {
                    close_session_locked();
                    return;
                } else {
                    remove_peer_locked(leaving_peer);
                }
            } else if (type == WireType::unreliable && len > 5) {
                events_.push_back({TransportEventKind::message, link->peer,
                                   std::vector<std::uint8_t>(buf.begin() + 5, buf.begin() + len), false});
            } else if (type == WireType::reliable_chunk && len >= 13) {
                std::uint32_t msg_id{};
                std::uint16_t idx{}, total{};
                std::memcpy(&msg_id, buf.data() + 5, 4);
                std::memcpy(&idx, buf.data() + 9, 2);
                std::memcpy(&total, buf.data() + 11, 2);
                if (total == 0 || idx >= total || total > 128) continue;

                std::uint8_t ack[11]{};
                std::memcpy(ack, &magic, 4);
                ack[4] = static_cast<std::uint8_t>(WireType::reliable_ack);
                std::memcpy(ack + 5, &msg_id, 4);
                std::memcpy(ack + 9, &idx, 2);
                send_raw(ep, ack, sizeof(ack));

                if (std::find(link->recent_completed.begin(), link->recent_completed.end(), msg_id) !=
                    link->recent_completed.end()) {
                    continue;
                }
                auto& asm_entry = link->in_assemblies[msg_id];
                if (asm_entry.total_chunks == 0) {
                    asm_entry.total_chunks = total;
                    asm_entry.created = now;
                    asm_entry.chunks.resize(total);
                }
                if (asm_entry.chunks[idx].empty()) {
                    asm_entry.chunks[idx].assign(buf.begin() + 13, buf.begin() + len);
                    asm_entry.received_chunks++;
                }
                if (asm_entry.received_chunks == asm_entry.total_chunks) {
                    std::vector<std::uint8_t> full;
                    for (const auto& c : asm_entry.chunks) full.insert(full.end(), c.begin(), c.end());
                    link->in_assemblies.erase(msg_id);
                    if (link->recent_completed.size() >= 128) link->recent_completed.pop_front();
                    link->recent_completed.push_back(msg_id);
                    events_.push_back({TransportEventKind::message, link->peer, std::move(full), true});
                }
            } else if (type == WireType::reliable_ack && len >= 11) {
                std::uint32_t msg_id{};
                std::uint16_t idx{};
                std::memcpy(&msg_id, buf.data() + 5, 4);
                std::memcpy(&idx, buf.data() + 9, 2);
                std::erase_if(link->out_queue, [&](const OutboundReliable& item) {
                    return item.msg_id == msg_id && item.chunk_index == idx;
                });
            }
        }
    }

    void tick() {
        if (!initialized_) return;
        std::lock_guard<std::mutex> lock(state_mutex_);
        const auto now = Clock::now();

        if (lobby_pending_ && now >= pending_join_deadline_) {
            lobby_pending_ = false;
            log_str("Timed out searching for room [" + room_code_ + "].");
            room_code_.clear();
        }

        if (role_ == TransportRole::guest && peers_.empty() && pending_host_ep_.ip_be) {
            if (now >= next_hello_retry_) {
                next_hello_retry_ = now + std::chrono::milliseconds(400);
                send_hello(pending_host_ep_);
            }
        }

        poll_sockets();
        if (public_search_ == PublicLobbySearch::searching && now >= public_search_deadline_) {
            public_search_ = PublicLobbySearch::ready;
            log_str("LAN room search found " + std::to_string(public_lobbies_.size()) + " public room(s).");
        }

        std::vector<PeerId> timed_out;
        for (auto& [pid, link] : peers_) {
            if (now - link.last_seen > PeerTimeout) {
                timed_out.push_back(pid);
                continue;
            }
            if (now >= link.next_ping) {
                link.next_ping = now + HeartbeatInterval;
                const std::uint32_t magic = WireMagic;
                std::uint8_t ping[5]{};
                std::memcpy(ping, &magic, 4);
                ping[4] = static_cast<std::uint8_t>(WireType::ping);
                send_raw(link.ep, ping, sizeof(ping));
            }
            for (auto& out : link.out_queue) {
                if (now >= out.next_send) {
                    out.next_send = now + ReliableRetryInterval;
                    send_raw(link.ep, out.packet.data(), out.packet.size());
                }
            }
        }

        for (PeerId pid : timed_out) {
            if (role_ == TransportRole::guest) {
                close_session_locked();
                break;
            } else {
                remove_peer_locked(pid);
            }
        }
    }

    void remove_peer_locked(PeerId peer) {
        auto it = peers_.find(peer);
        if (it == peers_.end()) return;
        const bool was_ready = it->second.ready;
        peers_.erase(it);
        if (was_ready) {
            std::erase_if(events_, [peer](const TransportEvent& ev) {
                return ev.peer == peer && ev.kind == TransportEventKind::message;
            });
            events_.push_back({TransportEventKind::peer_left, peer, {}, true});
        }
    }

    void close_session_locked() {
        const std::uint32_t magic = WireMagic;
        std::uint8_t bye[5]{};
        std::memcpy(bye, &magic, 4);
        bye[4] = static_cast<std::uint8_t>(WireType::bye);
        for (const auto& [pid, link] : peers_) send_raw(link.ep, bye, sizeof(bye));
        peers_.clear();
        kicked_.clear();
        public_lobby_ = false;
        lobby_pending_ = false;
        lobby_server_id_ = 0;
        lobby_campaign_ = Campaign::deep;
        host_peer_id_ = 0;
        pending_host_ep_ = {};
        room_code_.clear();
        if (std::exchange(role_, TransportRole::idle) != TransportRole::idle) {
            events_.clear();
            events_.push_back({TransportEventKind::session_ended, 0, {}, true});
        }
    }

    void close_session() {
        std::lock_guard<std::mutex> lock(state_mutex_);
        close_session_locked();
    }

    bool send(PeerId peer, const std::uint8_t* bytes, std::size_t length, bool reliable) {
        if (!bytes || !length) return false;
        std::lock_guard<std::mutex> lock(state_mutex_);
        auto it = peers_.find(peer);
        if (it == peers_.end() || !it->second.ready) return false;
        auto& link = it->second;
        const std::uint32_t magic = WireMagic;

        if (!reliable && length <= MaxChunkPayload) {
            std::vector<std::uint8_t> pkt(5 + length);
            std::memcpy(pkt.data(), &magic, 4);
            pkt[4] = static_cast<std::uint8_t>(WireType::unreliable);
            std::memcpy(pkt.data() + 5, bytes, length);
            send_raw(link.ep, pkt.data(), pkt.size());
            return true;
        }

        const std::uint16_t total = static_cast<std::uint16_t>((length + MaxChunkPayload - 1) / MaxChunkPayload);
        if (total == 0 || total > 128) return false;
        const std::uint32_t msg_id = link.next_out_msg_id++;
        const auto now = Clock::now();
        for (std::uint16_t idx = 0; idx < total; ++idx) {
            const std::size_t offset = static_cast<std::size_t>(idx) * MaxChunkPayload;
            const std::size_t chunk_len = std::min<std::size_t>(MaxChunkPayload, length - offset);
            std::vector<std::uint8_t> pkt(13 + chunk_len);
            std::memcpy(pkt.data(), &magic, 4);
            pkt[4] = static_cast<std::uint8_t>(WireType::reliable_chunk);
            std::memcpy(pkt.data() + 5, &msg_id, 4);
            std::memcpy(pkt.data() + 9, &idx, 2);
            std::memcpy(pkt.data() + 11, &total, 2);
            std::memcpy(pkt.data() + 13, bytes + offset, chunk_len);
            send_raw(link.ep, pkt.data(), pkt.size());
            link.out_queue.push_back({msg_id, idx, total, std::move(pkt), now + ReliableRetryInterval});
        }
        return true;
    }

    void (*log_fn_)(const char*){};
    std::filesystem::path config_path_;
    std::uint16_t local_bind_port_{0};
    std::uint16_t actual_port_{0};

    bool wsa_ready_{};
    bool initialized_{};
    SOCKET sock_{INVALID_SOCKET};
    SOCKET lan_sock_{INVALID_SOCKET};

    mutable std::mutex state_mutex_;
    PeerId local_id_{};
    std::string local_name_utf8_{"Delver"};
    TransportRole role_{TransportRole::idle};
    std::string room_code_;
    std::string lobby_name_utf8_{"Abyss Multiplayer"};
    bool public_lobby_{};
    bool lobby_pending_{};
    bool lobby_pvp_{};
    std::uint64_t lobby_server_id_{};
    Campaign lobby_campaign_{Campaign::deep};
    PeerId host_peer_id_{};
    Endpoint pending_host_ep_{};
    Clock::time_point pending_join_deadline_{};
    Clock::time_point next_hello_retry_{};
    Clock::time_point public_search_deadline_{};

    std::map<PeerId, PeerLink> peers_;
    BanStore bans_;
    std::map<PeerId, std::wstring> banned_;
    std::set<PeerId> kicked_;
    std::deque<TransportEvent> events_;

    PublicLobbySearch public_search_{PublicLobbySearch::ready};
    std::vector<PublicLobby> public_lobbies_;
    std::map<std::uint64_t, Endpoint> public_endpoints_;
};

LanTransport::LanTransport(void (*log)(const char*)) : impl_(std::make_unique<Impl>(log)) {}
LanTransport::~LanTransport() = default;
bool LanTransport::initialize() { return impl_->initialize(); }
bool LanTransport::ready() const {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    return impl_->initialized_;
}
void LanTransport::tick() { impl_->tick(); }

bool LanTransport::host_or_invite(bool show_invites, std::string_view name, bool public_lobby, bool pvp,
                                    std::uint64_t server_id, Campaign campaign) {
    return impl_->host_or_invite(show_invites, name, public_lobby, pvp, server_id, campaign);
}

bool LanTransport::join_by_code(std::string_view code) { return impl_->join_by_code(code); }

std::wstring LanTransport::room_code() const {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    return utf8_to_wide(impl_->room_code_);
}

void LanTransport::copy_code_to_clipboard() const { impl_->copy_code_to_clipboard(); }
void LanTransport::set_player_profile(std::wstring_view name) {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    if (!name.empty()) impl_->local_name_utf8_ = wide_to_utf8(name);
    impl_->save_config();
}
PeerId LanTransport::pending_invite_lobby() const { return 0; }
bool LanTransport::join_pending_invite(PeerId) { return false; }

bool LanTransport::is_public_lobby() const {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    return impl_->public_lobby_;
}

bool LanTransport::set_lobby_visibility(bool make_public, bool pvp) {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    if (impl_->role_ != TransportRole::host) return false;
    impl_->public_lobby_ = make_public;
    impl_->lobby_pvp_ = pvp;
    return true;
}

bool LanTransport::browse_public_lobbies() {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    return impl_->browse_public_lobbies();
}

bool LanTransport::join_public_lobby(std::uint64_t lobby) {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    return impl_->join_public_lobby(lobby);
}

PublicLobbySearch LanTransport::public_lobby_search() const {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    return impl_->public_search_;
}

const std::vector<PublicLobby>& LanTransport::public_lobbies() const { return impl_->public_lobbies_; }

void LanTransport::set_lobby_pvp(bool enabled) {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    impl_->lobby_pvp_ = enabled;
}

bool LanTransport::lobby_pending() const {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    return impl_->lobby_pending_;
}

std::vector<PeerId> LanTransport::lobby_members() const {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    std::vector<PeerId> out;
    if (impl_->role_ == TransportRole::idle) return out;
    out.push_back(impl_->local_id_);
    for (const auto& [pid, link] : impl_->peers_) {
        if (link.ready) out.push_back(pid);
    }
    return out;
}

bool LanTransport::lobby_full() const {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    return impl_->peers_.size() >= MaxGuests;
}

std::wstring LanTransport::lobby_name() const {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    if (impl_->role_ == TransportRole::idle) return {};
    return utf8_to_wide(impl_->lobby_name_utf8_);
}

std::uint64_t LanTransport::lobby_server_id() const {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    return impl_->lobby_server_id_;
}

Campaign LanTransport::lobby_campaign() const {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    return impl_->lobby_campaign_;
}

void LanTransport::leave() { impl_->close_session(); }

void LanTransport::disconnect(PeerId peer) {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    if (impl_->role_ == TransportRole::guest) {
        impl_->close_session_locked();
    } else {
        impl_->remove_peer_locked(peer);
    }
}

bool LanTransport::peer_connected(PeerId peer) const {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    auto it = impl_->peers_.find(peer);
    return it != impl_->peers_.end() && it->second.ready;
}

bool LanTransport::kick(PeerId peer) {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    if (impl_->role_ != TransportRole::host || !peer || peer == impl_->local_id_) return false;
    if (!impl_->peers_.contains(peer)) return false;
    impl_->kicked_.insert(peer);
    impl_->remove_peer_locked(peer);
    return true;
}

bool LanTransport::ban(PeerId peer) {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    if (impl_->role_ != TransportRole::host || !peer || peer == impl_->local_id_) return false;
    auto it = impl_->peers_.find(peer);
    if (it == impl_->peers_.end()) return false;
    const std::wstring wname = it->second.name;
    if (!impl_->bans_.add(peer, wname)) return false;
    impl_->banned_[peer] = wname;
    impl_->remove_peer_locked(peer);
    return true;
}

bool LanTransport::unban(PeerId peer) {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    if (impl_->role_ == TransportRole::guest || !impl_->banned_.contains(peer)) return false;
    if (!impl_->bans_.remove(peer)) return false;
    impl_->banned_.erase(peer);
    return true;
}

std::vector<BannedPlayer> LanTransport::banned_players() const {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    std::vector<BannedPlayer> out;
    for (const auto& [pid, wname] : impl_->banned_) {
        out.push_back({pid, wname.empty() ? std::to_wstring(pid) : wname});
    }
    return out;
}

TransportRole LanTransport::role() const {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    return impl_->role_;
}

PeerId LanTransport::local_id() const {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    return impl_->local_id_;
}

std::wstring LanTransport::local_name() const {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    return utf8_to_wide(impl_->local_name_utf8_);
}

std::shared_ptr<const std::wstring> LanTransport::display_name(PeerId peer) {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    auto it = impl_->peers_.find(peer);
    if (it == impl_->peers_.end()) return {};
    return std::make_shared<const std::wstring>(it->second.name.empty() ? std::to_wstring(peer) : it->second.name);
}

bool LanTransport::send(PeerId peer, const std::uint8_t* bytes, std::size_t length, bool reliable) {
    return impl_->send(peer, bytes, length, reliable);
}

bool LanTransport::next_event(TransportEvent& event) {
    std::lock_guard<std::mutex> lock(impl_->state_mutex_);
    if (impl_->events_.empty()) return false;
    event = std::move(impl_->events_.front());
    impl_->events_.pop_front();
    return true;
}

} // namespace abyss

extern "C" BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        auto write_layout = [](const std::filesystem::path& dir) {
            std::error_code ec;
            if (dir.empty() || !std::filesystem::is_directory(dir, ec)) return;
            const auto layout_path = dir / L"MemberVariableLayout.ini";
            if (std::filesystem::exists(layout_path, ec)) {
                std::ifstream in(layout_path, std::ios::binary);
                std::string existing((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                if (existing.find("ClassDefaultObject = 0x178") != std::string::npos) return;
            }
            std::ofstream out(layout_path, std::ios::binary | std::ios::trunc);
            if (!out) return;
            static constexpr std::string_view kLayout =
                "; Made in Abyss: Binary Star Falling into Darkness (UE 4.25)\r\n"
                "[UClass]\r\n"
                "ClassConfigName = 0x144\r\n"
                "ClassDefaultObject = 0x178\r\n"
                "Interfaces = 0x238\r\n";
            out.write(kLayout.data(), static_cast<std::streamsize>(kLayout.size()));
        };

        if (HMODULE ue4ss = GetModuleHandleW(L"UE4SS.dll")) {
            wchar_t path[MAX_PATH]{};
            if (GetModuleFileNameW(ue4ss, path, MAX_PATH)) {
                write_layout(std::filesystem::path(path).parent_path());
            }
        }
        wchar_t spath[MAX_PATH]{};
        if (GetModuleFileNameW(hinst, spath, MAX_PATH)) {
            const auto mod_root = std::filesystem::path(spath).parent_path().parent_path();
            const auto mods_dir = mod_root.parent_path();
            write_layout(mods_dir.parent_path());
            write_layout(mods_dir.parent_path() / L"ue4ss");
        }
    }
    return TRUE;
}