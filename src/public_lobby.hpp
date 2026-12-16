#pragma once

#include "types.hpp"

#include <cstdint>
#include <string>

namespace abyss {

/// A locally persisted ban and the last known LAN player name.
struct BannedPlayer {
    PeerId peer{};
    std::wstring display_name;
    bool operator==(const BannedPlayer&) const = default;
};

/// One compatible, joinable lobby found on the local network.
struct PublicLobby {
    std::uint64_t id{};
    std::wstring name;
    unsigned players{};
    unsigned capacity{};
    bool pvp{};
    bool operator==(const PublicLobby&) const = default;
};

/// State of the last explicitly requested public lobby search.
enum class PublicLobbySearch { idle, searching, ready, failed };

} // namespace abyss
