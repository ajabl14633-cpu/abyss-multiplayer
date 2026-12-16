#pragma once

#include "public_lobby.hpp"
#include "types.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace abyss {

enum class TransportRole { idle, host, guest };
enum class TransportEventKind { peer_joined, peer_left, message, session_ended };

struct TransportEvent {
    TransportEventKind kind{};
    PeerId peer{};
    std::vector<std::uint8_t> bytes;
    bool reliable{};
};

class LanTransport {
public:
    explicit LanTransport(void (*log)(const char*) = nullptr);
    ~LanTransport();

    bool initialize();
    bool ready() const;
    void tick();

    bool host_or_invite(bool show_invites = true, std::string_view name = {},
                        bool public_lobby = false, bool pvp = false, std::uint64_t server_id = 0,
                        Campaign campaign = Campaign::deep);
    bool join_by_code(std::string_view code);
    std::wstring room_code() const;
    void copy_code_to_clipboard() const;
    void set_player_profile(std::wstring_view name);

    PeerId pending_invite_lobby() const;
    bool join_pending_invite(PeerId expected);
    bool is_public_lobby() const;
    bool set_lobby_visibility(bool make_public, bool pvp);
    bool browse_public_lobbies();
    bool join_public_lobby(std::uint64_t lobby);
    PublicLobbySearch public_lobby_search() const;
    const std::vector<PublicLobby>& public_lobbies() const;
    void set_lobby_pvp(bool enabled);
    bool lobby_pending() const;
    std::vector<PeerId> lobby_members() const;
    bool lobby_full() const;
    std::wstring lobby_name() const;
    std::uint64_t lobby_server_id() const;
    Campaign lobby_campaign() const;

    void leave();
    void disconnect(PeerId peer);
    bool peer_connected(PeerId peer) const;
    bool kick(PeerId peer);
    bool ban(PeerId peer);
    bool unban(PeerId peer);
    std::vector<BannedPlayer> banned_players() const;

    TransportRole role() const;
    PeerId local_id() const;
    std::wstring local_name() const;
    std::shared_ptr<const std::wstring> display_name(PeerId peer);

    bool send(PeerId peer, const std::uint8_t* bytes, std::size_t length, bool reliable);
    bool next_event(TransportEvent& event);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace abyss
