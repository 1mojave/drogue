# Pullcord

A Discord client for Windows and Linux that looks and works like Ripcord, written in C++ with Qt. Ripcord stopped getting updates in 2021. Pullcord keeps its layout, menus and shortcuts, and talks to Discord as it is today.

## What works

- Servers, channels, threads, direct messages and unread counts
- Tabs with their own back and forward history, several windows, and tabs restored at launch
- Bookmark folders, friends, mentions, notifications and the event log
- Sending, replying, editing, deleting, reactions, mentions and file uploads
- Images, embeds, moving GIFs, and bot messages with sections, buttons and menus
- Pictures, videos and sound files open inside Pullcord
- Several accounts at once, each listed under its username
- Avatar decorations, name colors, server tags, custom statuses, bios and pronouns, each with its own switch in Preferences
- Smooth scrolling that follows your system's scroll speed
- Your favorite GIFs from Discord: view, send, add and remove
- Search, pinned messages, users list, typing indicators and tray notifications
- Server settings: channels, roles, members, invites, bans, emoji and the audit log
- The Carbon, Stealth, Polar and Sakura themes

Voice, video and Slack are not included.

## Shortcuts

| Keys | Action |
| --- | --- |
| Ctrl+K | Go to a channel or person |
| Ctrl+T, Ctrl+W, Ctrl+Shift+T | New tab, close tab, reopen tab |
| Ctrl+Tab, Ctrl+Shift+Tab | Next and previous tab |
| Ctrl+N | New window |
| Alt+Left, Alt+Right, mouse side buttons | Back and forward in a tab |
| Ctrl+Shift+Y, Ctrl+D, Ctrl+L | Accounts, notifications, event log |
| Ctrl+G, Ctrl+@ | Friends, mentions |
| Ctrl+R, Ctrl+E | Reply to or edit the selected message |
| Up in an empty message box | Edit your last message |
| Ctrl+Shift+E, Ctrl+Shift+G | Emoji, GIFs |
| Ctrl+F | Search |
| Ctrl+U, Ctrl+I | Users list, channel properties |
| Alt+0 | Show or hide the sidebar |

Right-click servers, channels, tabs, people and messages for more. Drag the strip on the right edge of the chat to scroll.

## Install

**Debian 13**

    sudo apt install ./pullcord_0.4.1_amd64.deb

**AppImage**, for Debian 13 and other Linux systems with glibc 2.38 or later

    sudo apt install libwebkit2gtk-4.1-0
    chmod +x Pullcord-0.4.1-x86_64.AppImage
    ./Pullcord-0.4.1-x86_64.AppImage

Use **Help > Add to Applications Menu** to get a menu entry and the right window icon.

**Windows 10 and 11**

Unzip the download and run `pullcord.exe`. Keep the other files next to it. The sign-in window needs the WebView2 runtime, which Windows 11 and up-to-date Windows 10 already have.

## Signing in

Open **Accounts** and press **Add Account**. Press it again to add another account. Discord's own login page opens, where you can scan the QR code, use a passkey or type your password. Pullcord never sees your password.

You stay signed in inside that browser window. It hides after you sign in, and Pullcord sends its requests through it. The session is stored on your computer the way any browser stores one, in `%LOCALAPPDATA%\Pullcord` on Windows and `~/.local/share/pullcord` on Linux. Deleting the account in Pullcord clears it.

If something goes wrong, look at the event log in the View menu. The same lines are in `log.txt` in the settings folder, without names, messages or IDs.

Discord does not approve unofficial clients and may limit or ban accounts that use them. Use it at your own risk.

## Build

You need CMake, a C++20 compiler and Qt 6.4 or later with Qt Multimedia. The build downloads the Phantom style, and on Windows the WebView2 loader.

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release
    cd build && cpack -C Release

`cpack` makes a Debian package on Linux and a zip on Windows. On Debian, first install:

    sudo apt install g++ cmake ninja-build pkg-config file qt6-base-dev qt6-multimedia-dev libwebkit2gtk-4.1-dev

`packaging/appimage.sh` makes the AppImage. It needs `patchelf`, `mksquashfs`, and the paths of a Qt folder and the AppImage runtime in `QT` and `APPIMAGE_RUNTIME`.

Add `-DPULLCORD_TESTS=ON` and run `ctest` for the tests.

See `CREDITS.md` for the work of others that Pullcord includes. Pullcord is not affiliated with Discord or with the makers of Ripcord.
