# Pullcord

A small, fast Discord client written in Rust, inspired by Ripcord. It draws its own window, so there is no bundled browser running in the background.

## What works

- Servers, channels, direct messages, tabs and unread markers
- Sending, replying, editing, deleting, reactions, mentions and file uploads
- Images, embeds and moving GIFs, including Tenor
- Your favourite GIFs from Discord: view, send, add and remove
- Search, pinned messages, member list, typing indicators, notifications
- Dark and light themes

Voice, video and Slack are not included.

## Install

**Debian 13**

    sudo apt install ./pullcord_0.1.0_amd64.deb

**Other Linux**

    chmod +x Pullcord-0.1.0-x86_64.AppImage
    ./Pullcord-0.1.0-x86_64.AppImage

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
