# Abyss Multiplayer

Play *Made in Abyss: Binary Star Falling into Darkness* with friends using a six-character room code. Host or join from the in-game menu with your normal save. (For different Wi-Fi networks, use LAN/VPN.) And yes enemy sync works and anything else needed for this to be a full multiplayer mod)

Back up your saves before playing. The mod is still in testing, and story events can overwrite your autosave.

## Install

1. Download the latest [GitHub Release](https://github.com/ajabl14633-cpu/abyss-multiplayer/releases/latest), or get the [installer bundle](https://github.com/ajabl14633-cpu/abyss-multiplayer/raw/refs/heads/main/dist/AbyssMultiplayerInstaller.zip) directly. It includes the installer and this quick guide. Everyone needs the same mod version.
2. Verify the automatically detected game `Win64` folder, or click **Browse...** to select it.
3. If the game folder is write-protected, run the installer as administrator.
4. Click **Install / Update Mod**. The installer bundles RE-UE4SS v4, configures it, and migrates legacy `Win64\Mods` contents into `Win64\ue4ss\Mods`.
5. Launch the game and use **Esc -> Multiplayer** from an Abyss layer. Multiplayer setup is handled in-game.

## Play

Launch the game and load your normal single-player save. Enter an Abyss layer from Orth, then press **Esc** and choose **Multiplayer**.

- **Host** an invite-only room and share its six-character code with the players you want to invite.
- **Join** by entering the room code. Rooms are never listed or discoverable through public browsing.
- When prompted, enter the name you want other players to see. It is saved for next time and can be changed the next time you host or join.
- **Leave** with **F8**. If the host leaves, the session ends.

Both players must be on the same Wi-Fi/LAN for automatic discovery and room-code joining. For different networks, a shared VPN may help only if it forwards local UDP broadcasts; many mesh VPNs do not, so cross-network play is not guaranteed. Choose the same campaign and meet on the same map. Some story events still play separately.

## Troubleshooting

If the game does not load, check `UE4SS.log` and `ue4ss\Mods\AbyssMultiplayer\multiplayer.log` in the game's `Win64` folder.

[Report a bug](https://github.com/ajabl14633-cpu/abyss-multiplayer/issues/new) with the map, your mod and UE4SS versions, whether you were hosting or joining, and what happened. The mod log is in `ue4ss\Mods\AbyssMultiplayer\multiplayer.log`.

## Contributing

Pull requests are welcome. See [CONTRIBUTING.md](CONTRIBUTING.md) for build instructions. A maintainer reviews and approves changes before merging them into `main`.

Tag a tested commit with a `v*` version (for example, `v0.2.0`) to automatically publish a GitHub Release with the installer. A scheduled check watches the parent project, [gorillatec/abyss-multiplayer](https://github.com/gorillatec/abyss-multiplayer), and opens a compatibility-review issue when it releases an update, with the suggested fork release tag shown in the issue title and body. Upstream code is not merged automatically; compatibility still needs review and testing.

## Credit and removal requests

Some code in this mod was borrowed from **AbyssCoop**. If the creator asks for this mod to be taken down, I will promptly remove it. If the request concerns only borrowed code, we will remove or replace that material. Contact the repository maintainer through [GitHub Issues](https://github.com/ajabl14633-cpu/abyss-multiplayer/issues).

Note: AI has been used to help develop this project.
