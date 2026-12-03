# Makyou Toususen launcher

A Windows x64 launcher for Yu Yu Hakusho: Makyou Toitsusen using the Genesis Plus GX libretro core and GekkoNet rollback.

## Play the portable build

1. Download the [Windows x64 ZIP](https://github.com/KuroRaiden/makyou-toususen-launcher/releases/latest) and extract the whole folder.
2. Open `Makyou Toususen launcher.exe` and select your original Japanese Mega Drive ROM in **Local play**. To play in English, select the included IPS from `patches/` and choose English.
3. Choose **Play locally** or open **Online rooms** to play with friends. See [Start Here](Start%20Here.txt) for in-game shortcuts.

The launcher supports four-player local and online matches, invite codes, and match chat. Remap gameplay actions under **Controls**. Under **Palettes**, edit each fighter's A / Start, B, and C colors and see changes in Preview 1–3. Online players share the palettes saved under Controller 1.

## Play online with a room code

Open **Online rooms**, enter a username, and select **Host a room**. When the code is ready, select **Copy room code** and share it. Your friends paste it into **Room code** in **Online rooms** and select **Join room**. The code tells the launcher where to connect and which game language to use. Everyone needs the same launcher build and game files.

Private rooms use the same STUN and AutoPunch approach as the [Gundam Seed Destiny Battle Assault PC Port](https://github.com/KuroRaiden/Gundam-Seed-Destiny-Battle-Assault-PC-Port). If your networks block a direct connection, use a shared LAN or VPN, or select **Use custom lobby server** under **Advanced connection settings** to use a relay everyone can reach.

## Send an invite in Discord

Open a room, select **Invite via Discord**, then **Copy Discord invite**, and paste it into Discord. Your friend copies the message, selects **Paste Discord invite** in Makyou's **Online rooms**, and confirms the room.

To use Discord's native game invites, enter the same Makyou **Application ID** in **Discord settings** on each launcher. Keep Discord desktop and Makyou open. When the room has an open seat, send a game invite from Discord. The recipient reviews and joins the room in Makyou.

The portable folder contains the Windows executables, runtime DLLs, controller database, launcher assets, and optional English IPS. Settings are saved in that folder. Supply your own ROM.

## English translation

The portable ZIP includes the English IPS by M.I.J.E.T. with translation assistance from HisshouBuraiKen, along with its original readme. [Romhacking.net listing](https://www.romhacking.net/translations/1222/) · [Translation project](https://mijet.eludevisibility.org/Yu%20Yu%20Hakusho/YuuYuuHakusho.html)

## Build and third-party notices

See the [Windows build instructions](source/BUILD.txt). The portable ZIP contains the complete corresponding source for the modified Genesis Plus GX core. The [Genesis Plus GX terms](licenses/Genesis%20Plus%20GX.txt) restrict redistribution to noncommercial use. See [licenses](licenses) for the remaining third-party notices.
