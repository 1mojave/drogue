#!/bin/sh
set -eu
: "${QT:?set QT to a Qt 6 folder}" "${APPIMAGE_RUNTIME:?set APPIMAGE_RUNTIME to the AppImage runtime file}"
root=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-$root/build-appimage}
patch=${PATCHELF:-patchelf}
app=$build/app

cmake -S "$root" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$QT"
cmake --build "$build"
rm -rf "$app"
cmake --install "$build" --prefix "$app/usr" --strip
version=$(sed -n 's/^CMAKE_PROJECT_VERSION:STATIC=//p' "$build/CMakeCache.txt")

for plugin in \
    platforms/libqxcb platforms/libqwayland-egl platforms/libqwayland-generic \
    xcbglintegrations/libqxcb-egl-integration xcbglintegrations/libqxcb-glx-integration \
    wayland-shell-integration/libxdg-shell wayland-graphics-integration-client/libqt-plugin-wayland-egl \
    wayland-decoration-client/libadwaita wayland-decoration-client/libbradient \
    platforminputcontexts/libcomposeplatforminputcontextplugin platforminputcontexts/libibusplatforminputcontextplugin \
    platformthemes/libqxdgdesktopportal iconengines/libqsvgicon \
    imageformats/libqgif imageformats/libqjpeg imageformats/libqwebp imageformats/libqico imageformats/libqsvg \
    multimedia/libffmpegmediaplugin tls/libqopensslbackend networkinformation/libqnetworkmanager; do
    install -Dm755 "$QT/plugins/$plugin.so" "$app/usr/plugins/$plugin.so"
done

system='^(ld-linux.*|lib(c|m|dl|rt|pthread|resolv|stdc\+\+|gcc_s|GL|EGL|GLX|GLdispatch|OpenGL|drm|gbm|X11|X11-xcb|xcb|xcb-dri[23]|wayland-client|fontconfig|freetype|harfbuzz|expat|z|asound|glib-2\.0|gobject-2\.0|gio-2\.0|gmodule-2\.0|gthread-2\.0|ssl|crypto|dbus-1|systemd|udev|va|va-drm|va-x11|vdpau))\.so'
mkdir -p "$app/usr/lib"
needed=$(find "$app/usr/bin/pullcord" "$app/usr/plugins" -type f -exec env LD_LIBRARY_PATH="$QT/lib" ldd {} +)
if printf '%s\n' "$needed" | grep 'not found'; then exit 1; fi
printf '%s\n' "$needed" | awk '$2 == "=>" { print $3 }' | sort -u | while read -r library; do
    name=${library##*/}
    printf '%s\n' "$name" | grep -qE "$system" && continue
    install -m755 "$library" "$app/usr/lib/$name"
    strip --strip-unneeded "$app/usr/lib/$name"
    "$patch" --set-rpath '$ORIGIN' "$app/usr/lib/$name"
done
"$patch" --set-rpath '$ORIGIN/../lib' "$app/usr/bin/pullcord"
printf '[Paths]\nPrefix=..\nPlugins=plugins\n' > "$app/usr/bin/qt.conf"

cp "$root/packaging/pullcord.desktop" "$app/"
cp "$root/assets/icon.png" "$app/pullcord.png"
ln -s pullcord.png "$app/.DirIcon"
printf '%s\n' '#!/bin/sh' 'exec "$(dirname "$(readlink -f "$0")")/usr/bin/pullcord" "$@"' > "$app/AppRun"
chmod 755 "$app/AppRun"

image=$build/Pullcord-$version-x86_64.AppImage
"${MKSQUASHFS:-mksquashfs}" "$app" "$build/app.squashfs" -root-owned -noappend -comp zstd -quiet
cat "$APPIMAGE_RUNTIME" "$build/app.squashfs" > "$image"
chmod 755 "$image"
ls -l "$image"
