#pragma once

#include "types.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace abyss {

/// A user action transferred from the Unreal UI to the session owner.
enum class MenuAction {
    invite, leave, save, load, new_server, teleport, teleport_all,
    pvp, heal, kick, ban, unban, duplicate_slot, delete_slot, carry_dead,
    start_server, duplicate_server, delete_server, toggle_server_pvp,
    teleport_to_player, grant_admin, revoke_admin, join_code, set_player_name
};

/// One click, with a selected player or slot and an optional display name.
struct MenuCommand {
    MenuAction action{};
    std::uint64_t selection{};
    std::wstring name;
};

/// One saved multiplayer checkpoint shown in the menu.
struct MenuSlot {
    std::uint64_t id{};
    std::wstring name;
    std::uint32_t level{};
    bool operator==(const MenuSlot&) const = default;
};

/// A saved campaign previously hosted by this local player.
struct MenuServerSave {
    std::uint64_t id{};
    std::wstring name;
    std::uint64_t runtime_seconds{};
    bool pvp{};
    bool operator==(const MenuServerSave&) const = default;
};

/// One lobby member shown regardless of their current map.
struct MenuPlayer {
    PeerId id{};
    std::wstring name;
    bool host{};
    bool local{};
    bool manageable{}; ///< This lobby member has an authenticated guest connection.
    bool admin{}; ///< The host granted this guest party controls for this connection.
    bool operator==(const MenuPlayer&) const = default;
};

/// Supplies labels and permissions without exposing transport or disk I/O to Unreal.
struct MenuView {
    std::wstring server_name;
    std::wstring room_code;
    std::shared_ptr<const std::vector<MenuSlot>> slots; ///< Replaced only when the slot catalog changes.
    std::vector<MenuPlayer> players;
    std::vector<BannedPlayer> bans;
    bool connected{};
    bool hosting{}; ///< Only the active host can grant roles or change server settings.
    bool busy{}; ///< A save, lobby transition, or restore is pending.
    std::uint64_t active_server{}; ///< The active hosted save cannot be deleted.
    bool can_create{};
    bool can_invite{};
    bool host_world_ready{};
    bool can_manage_bans{};
    bool pvp_enabled{};
    bool carry_dead_enabled{}; ///< Allows Corpse-Weepers to pick up fallen players and supporters.
    bool joining{};
    bool join_failed{};
    std::shared_ptr<const std::vector<MenuServerSave>> hosted_servers; ///< Newest host session first.
    bool can_change_rules{}; ///< Active lobby host rights, including while in Orth.
    bool admin{}; ///< The local guest has been granted party controls.
    bool party_ready{}; ///< A playable local pawn is ready for player actions.
    /// An empty local profile has no saved records yet.
    const std::vector<MenuSlot>& slot_list() const {
        static const std::vector<MenuSlot> empty;
        return slots ? *slots : empty;
    }
    const std::vector<MenuServerSave>& server_list() const {
        static const std::vector<MenuServerSave> empty;
        return hosted_servers ? *hosted_servers : empty;
    }
    bool operator==(const MenuView&) const = default;
};

} // namespace abyss
