#!/usr/bin/env bash
# The builds and the instruments in one folder (the release's portable archive; the installers
# are made from it):
#   plugin/tools/package.sh <platform>   ->  dist/dussek-<version>-<platform>/ (its path printed last)
# Both plugins, Dussek and Weidinger (the brass, a preview): the standalones, the LV2, CLAP and VST3
# bundles as built (on macOS the AudioUnit too), every instrument's committed files (each plugin
# lists its own), the license, the third-party notices (packaging/notices.py) and README.txt; on Linux also install.sh, uninstall.sh, the desktop entries and the icon.
# Run from the repository's root after `just plugin`.
set -euo pipefail
platform=${1:?usage: package.sh linux|linux-arm64|macos|windows}
version=$(sed -n 's/^project(dussek-plugin VERSION \([0-9.]*\).*/\1/p' plugin/CMakeLists.txt)
[ -n "$version" ] || { echo "package.sh: no version in plugin/CMakeLists.txt" >&2; exit 1; }
bin=plugin/build/bin
out=dist/dussek-$version-$platform
rm -rf "$out"
mkdir -p "$out/instruments"
for p in dussek weidinger; do
    for f in $p $p.exe $p.lv2 $p.clap $p.vst3 $p.component; do
        [ -e "$bin/$f" ] && cp -R "$bin/$f" "$out/"
    done
done
# without the symbols a debugger wants, more than a third of each file (macOS keeps them: its files are signed as they are linked)
if [ "$platform" != macos ]; then
    find "$out" -type f \( -name dussek -o -name weidinger -o -name '*.exe' -o -name '*.so' -o -name '*.dll' \
        -o -name '*.clap' -o -name '*.vst3' \) -exec strip --strip-unneeded {} +
fi
# macOS: the standalones as apps (the build makes plain ones)
if [ "$platform" = macos ]; then
    packaging/macos/make-app.sh "$out/dussek" "$version" "$out/Dussek.app"
    packaging/macos/make-app.sh "$out/weidinger" "$version" "$out/Weidinger.app"
    rm "$out/dussek" "$out/weidinger"
fi
# the exports as committed (no caches, nothing untracked); the installers keep the brass apart
# (packaging/split-brass.sh: with Weidinger only)
git ls-files -z instruments | while IFS= read -r -d '' f; do
    mkdir -p "$out/$(dirname "$f")"
    cp "$f" "$out/$f"
done
cp LICENSE "$out/LICENSE.txt"
python3 packaging/notices.py "$platform" "$out/THIRD-PARTY-NOTICES.txt"
commit=$(git describe --always --dirty 2>/dev/null || echo unknown)
tested="The standalone, LV2, CLAP and VST3 are tested on Linux, Windows and macOS, the AudioUnit
on macOS too. Where a host offers LV2 or CLAP, prefer them: the
VST3 has limits (no presets in the host's menu, no diagnostics panels in some hosts)."
case $platform in
    linux | linux-arm64)
        chip=$([ "$platform" = linux ] && echo x86-64 || echo "64-bit ARM (a Raspberry Pi with a 64-bit system)")
        cp packaging/linux/install.sh packaging/linux/uninstall.sh packaging/linux/dussek.desktop packaging/linux/weidinger.desktop "$out/"
        cp packaging/icon/dussek.png packaging/icon/weidinger.png "$out/"
        glibc=$(ldd --version 2>/dev/null | sed -n '1s/.* \([0-9][0-9.]*\)$/\1/p')
        glibc=${glibc:-unknown}
        how="Without installing, ./dussek and ./weidinger play the instruments beside them.
Install: ./install.sh (for you: ~/.lv2, ~/.clap, ~/.vst3, ~/.local/bin, the instruments in
~/.local/share/dussek), or sudo ./install.sh --system (for every user, under /usr/local; CLAP in /usr/lib/clap).
Run it again to update; ./uninstall.sh removes it (your presets and own instruments stay).
The standalones play through JACK when a JACK server runs (PipeWire's too), else through the
system's audio.
Built for $chip with glibc $glibc: a Linux with glibc $glibc or newer." ;;
    macos)
        how="Install: the release's dussek-$version-macos.pkg does all of this. Without installing,
Dussek.app and Weidinger.app play the instruments beside them: open them from this folder. For the plugins, put
this whole folder where your host looks (they find the instruments beside them), or by hand:
copy the folder \"instruments\" into ~/Library/Application Support/Dussek, the bundles into
~/Library/Audio/Plug-Ins/LV2, …/CLAP, …/VST3, …/Components (the AudioUnits, for Logic Pro and
GarageBand). Not signed: the first time, right-click the app and choose Open, or run
  xattr -dr com.apple.quarantine Dussek.app dussek.lv2 dussek.clap dussek.vst3 dussek.component \\
    Weidinger.app weidinger.lv2 weidinger.clap weidinger.vst3 weidinger.component
Built for Apple silicon and Intel (one universal build), macOS 13.3 or newer." ;;
    windows)
        how="Install: the release's dussek-$version-windows-setup.exe does all of this. Without installing,
dussek.exe and weidinger.exe play the instruments beside them: start them from this folder. For the
plugins, put this whole folder where your host looks, e.g. into C:\\Program Files\\Common Files\\VST3
(they find the instruments beside them), or by hand: copy the folder \"instruments\" into %APPDATA%\\Dussek, dussek.vst3 and weidinger.vst3
into C:\\Program Files\\Common Files\\VST3, dussek.clap and weidinger.clap into
C:\\Program Files\\Common Files\\CLAP, dussek.lv2 and weidinger.lv2 into %APPDATA%\\LV2.
Built with MinGW (UCRT): Windows 10 or newer, 64 bit. Not signed: Windows may warn about an
unknown publisher (\"More info\", then \"Run anyway\")." ;;
    *)
        echo "package.sh: unknown platform $platform" >&2; exit 2 ;;
esac
cat > "$out/README.txt" <<TXT
Dussek $version ($platform, commit $commit): a physically modeled piano, harpsichords, harps and
percussion, as a standalone and LV2, CLAP and VST3 plugins. https://github.com/ccoors/dussek

Weidinger, beside it: the brass (trumpet, horn, tenor and bass trombone, tuba), physically modeled
from the same sources, as its own standalone and plugins. A preview: its instruments are marked
experimental, and its sound and controls may still change.

$how

$tested
The code is AGPL-3.0-or-later (LICENSE.txt); the libraries built into it are in
THIRD-PARTY-NOTICES.txt; each instrument's license is in its folder.
TXT
echo "$out"
