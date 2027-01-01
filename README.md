# Pullcord

A small, fast Discord client written in Rust, inspired by Ripcord. It draws its own window, so there is no bundled browser running in the background.

## What works

- Servers, channels, direct messages and unread markers
- Tabs with their own back and forward history, restored when you start again
- Bookmarks in folders, a Friends page and a Notifications page
- Sending, replying, editing, deleting, reactions, mentions and file uploads
- Images, embeds and moving GIFs, including Tenor
- Your favourite GIFs from Discord: view, send, add and remove
- Search, pinned messages, member list, typing indicators, notifications
- Muting, ignoring people, name overrides, and going idle automatically
- Four themes: Carbon, Stealth, Polar and Sakura

Voice, video and Slack are not included.

## Shortcuts

| Keys | Action |
| --- | --- |
| Ctrl+K or Ctrl+P | Jump to a channel or person |
| Ctrl+T, Ctrl+W, Ctrl+Shift+T | New tab, close tab, reopen tab |
| Ctrl+Tab, Ctrl+1 to Ctrl+9 | Move between tabs |
| Alt+Left, Alt+Right, mouse side buttons | Back and forward in a tab |
| Ctrl+D, Ctrl+G, Ctrl+Shift+2 | Notifications, friends, mentions |
| Ctrl+R, Ctrl+E | Reply to or edit the selected message |
| Ctrl+Shift+E | Emoji |
| Ctrl+U, Ctrl+I | Users list, channel properties |
| Alt+0 | Show or hide the sidebar |

Right-click servers, channels, tabs, people and messages for more.

## Install

**Debian 13**

    sudo apt install ./pullcord_0.2.0_amd64.deb

**Other Linux**

    chmod +x Pullcord-0.2.0-x86_64.AppImage
    ./Pullcord-0.2.0-x86_64.AppImage

The sign-in window needs WebKitGTK 4.1. The Debian package brings it in. With the AppImage, install it once with `sudo apt install libwebkit2gtk-4.1-0`.

**Windows**

Unzip the download and run `pullcord.exe`. Keep `pullcord-login.exe` in the same folder.

## Signing in

Press **Sign in with Discord**. Discord's own login page opens, where you can scan the QR code, use a passkey or type your password. Pullcord never sees your password. The session is kept in your system keyring, or in a file only your user can read if there is no keyring.

Discord does not approve unofficial clients and may limit or ban accounts that use them. Use it at your own risk.

## Build

    cargo build --release
    cargo build --release --manifest-path login/Cargo.toml

Put `pullcord-login` next to `pullcord`. On Debian you need `g++`, `pkg-config` and `libwebkit2gtk-4.1-dev`. `packaging/linux.sh` makes the Debian package, and also the AppImage when `APPIMAGE_RUNTIME` points to the [AppImage runtime](https://github.com/AppImage/type2-runtime).

Pullcord is not affiliated with Discord or with the makers of Ripcord.
