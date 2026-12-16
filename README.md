# Abyss Multiplayer

Play *Made in Abyss: Binary Star Falling into Darkness* with friends using a six-character room code. Host or join from the in-game menu with your normal save. (For different Wi-Fi networks, use LAN/VPN.)

Back up your saves before playing. The mod is still in testing, and story events can overwrite your autosave.

## Install

1. Download the latest [GitHub Release](https://github.com/ajabl14633-cpu/abyss-multiplayer/releases/latest), or get the [standalone installer](https://github.com/ajabl14633-cpu/abyss-multiplayer/raw/refs/heads/main/dist/AbyssMultiplayerInstaller.exe) directly. Everyone needs the same mod version.
2. Verify the automatically detected game `Win64` folder, or click **Browse...** to select it.
3. If the game folder is write-protected, run the installer as administrator.
4. Click **Install / Update Mod**. The installer bundles RE-UE4SS v4, configures it, and migrates legacy `Win64\Mods` contents into `Win64\ue4ss\Mods`.
5. Launch the game and use **Esc -> Multiplayer** from an Abyss layer. Multiplayer setup is handled in-game.

## Play

Launch the game and load your normal single-player save. Enter an Abyss layer from Orth, then press **Esc** and choose **Multiplayer**.

- **Host** a private room and share its six-character code, or choose **Public** so players on the same local network can find it in the browser.
- **Join** a private room by entering its code, or browse and join a public room on the local network.
- **Leave** with **F8**. If the host leaves, the session ends.

Both players must be on the same Wi-Fi/LAN for automatic discovery and room-code joining. For different networks, a shared VPN may help only if it forwards local UDP broadcasts; many mesh VPNs do not, so cross-network play is not guaranteed. Choose the same campaign and meet on the same map. Some story events still play separately.

## Troubleshooting

If the game does not load, check `UE4SS.log` and `ue4ss\Mods\AbyssMultiplayer\multiplayer.log` in the game's `Win64` folder.

[Report a bug](https://github.com/ajabl14633-cpu/abyss-multiplayer/issues/new) with the map, your mod and UE4SS versions, whether you were hosting or joining, and what happened. The mod log is in `ue4ss\Mods\AbyssMultiplayer\multiplayer.log`.

## Contributing

Pull requests are welcome. See [CONTRIBUTING.md](CONTRIBUTING.md) for build instructions. A maintainer reviews and approves changes before merging them into `main`.

Tag a commit with a `v*` version (for example, `v0.2.0`) to automatically publish a GitHub Release with the installer. A scheduled check watches the parent project, [gorillatec/abyss-multiplayer](https://github.com/gorillatec/abyss-multiplayer), and opens a compatibility-review issue for releases newer than `v0.1.75`. It suggests a fork version by incrementing the first numeric component and preserving the rest (upstream `v0.1.75` -> this mod `v1.1.75`; upstream `v2.0` -> this mod `v3.0`). Upstream code is not merged automatically; compatibility still needs review and testing.

## Credit and removal requests

Some code in this mod was borrowed from **AbyssCoop**. If the creator asks for this mod to be taken down, I will promptly remove it. If the request concerns only borrowed code, we will remove or replace that material. Contact the repository maintainer through [GitHub Issues](https://github.com/ajabl14633-cpu/abyss-multiplayer/issues).

Note: AI has been used to help develop this project.
