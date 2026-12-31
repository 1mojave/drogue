#!/bin/sh
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
out=$root/dist
version=$(sed -n 's/^version = "\(.*\)"/\1/p' "$root/Cargo.toml" | head -n 1)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$out"

files() {
    install -Dm755 "$root/target/release/pullcord" "$1/usr/$2/pullcord"
    install -Dm755 "$root/login/target/release/pullcord-login" "$1/usr/$2/pullcord-login"
    install -Dm644 "$root/packaging/pullcord.desktop" "$1/usr/share/applications/pullcord.desktop"
    install -Dm644 "$root/assets/icon.png" "$1/usr/share/icons/hicolor/256x256/apps/pullcord.png"
    install -Dm644 "$root/LICENSE" "$1/usr/share/doc/pullcord/copyright"
}

deb=$work/deb
files "$deb" bin
mkdir -p "$deb/DEBIAN"
cat > "$deb/DEBIAN/control" <<END
Package: pullcord
Version: $version
Architecture: amd64
Maintainer: Pullcord contributors <noreply@pullcord.invalid>
Section: net
Priority: optional
Installed-Size: $(du -sk "$deb/usr" | cut -f1)
Depends: libc6 (>= 2.35), libstdc++6, libgcc-s1, libx11-6, libx11-xcb1, libxcb1, libxcursor1, libxi6, libxrender1, libxkbcommon0, libxkbcommon-x11-0, libwayland-client0, libwayland-egl1, libegl1, libgl1, libfontconfig1, libdbus-1-3
Recommends: libwebkit2gtk-4.1-0
Suggests: xdg-desktop-portal, fonts-noto-cjk
Description: Small, fast Discord client
 Text chat, images, GIFs and favourite GIFs in a light native window.
END
dpkg-deb --root-owner-group --build "$deb" "$out/pullcord_${version}_amd64.deb"

if [ -n "${APPIMAGE_RUNTIME:-}" ]; then
    app=$work/app
    files "$app" bin
    mkdir -p "$app/usr/lib"
    for name in libXcursor.so.1 libXi.so.6 libXrender.so.1 libXfixes.so.3 libxkbcommon.so.0 libxkbcommon-x11.so.0 libxcb-xkb.so.1 libwayland-egl.so.1; do
        for folder in $(printf %s "${LIBRARY_PATHS:-}" | tr : ' ') /usr/lib/x86_64-linux-gnu; do
            [ -e "$folder/$name" ] || continue
            cp -L "$folder/$name" "$app/usr/lib/$name"
            break
        done
        [ -e "$app/usr/lib/$name" ] || { echo "missing $name" >&2; exit 1; }
    done
    cp "$root/packaging/pullcord.desktop" "$root/assets/icon.png" "$app/"
    mv "$app/icon.png" "$app/pullcord.png"
    ln -s pullcord.png "$app/.DirIcon"
    printf '%s\n' '#!/bin/sh' 'here=$(dirname "$(readlink -f "$0")")' 'export LD_LIBRARY_PATH="$here/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"' 'exec "$here/usr/bin/pullcord" "$@"' > "$app/AppRun"
    chmod 755 "$app/AppRun"
    image=$out/Pullcord-$version-x86_64.AppImage
    "${MKSQUASHFS:-mksquashfs}" "$app" "$work/app.squashfs" -root-owned -noappend -comp zstd -quiet
    cat "$APPIMAGE_RUNTIME" "$work/app.squashfs" > "$image"
    chmod 755 "$image"
fi
ls -l "$out"
