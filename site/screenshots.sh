#!/bin/bash
# The website's screenshots of the standalone, taken on a virtual display (Xvfb) at twice the size:
#   site/screenshots.sh <out folder>
# grand-sound.png, grand-felt.png, grand-mics.png (Grand A's tabs), grand-visualization.png (the
# Visualization panel, a chord ringing with the sustain latch), vibraphone.png (an instrument of
# another kind); Weidinger's: weidinger-<instrument>.png for each of its instruments (its Sound tab, the microphones at
# Player: its bell as held) and weidinger-<instrument>-bell.png (its drawings alone, its card's picture), weidinger-player.png (the tenor trombone's Player tab), weidinger-mics.png (the horn at
# Close 1). Each run starts a standalone with one instrument and its own empty settings; its
# audio goes to an unconnected JACK client (a dummy jackd when none runs: CI), never to speakers.
# Needs Xvfb, xdotool, ImageMagick's import, and plugin/build/bin/dussek and weidinger (`just plugin`).
set -euo pipefail
out=$(mkdir -p "${1:?usage: screenshots.sh <out folder>}" && cd "$1" && pwd)
repo=$(cd "$(dirname "$0")/.." && pwd)
scale=2
display=:${SCREENSHOT_DISPLAY:-97}
tmp=$(mktemp -d)
pids=()
cleanup() {
    for p in "${pids[@]}"; do kill "$p" 2>/dev/null || true; done
    rm -rf "$tmp"
}
trap cleanup EXIT

Xvfb "$display" -noreset -screen 0 2100x1500x24 >/dev/null 2>&1 &
pids+=($!)
# a JACK server for the standalone's audio: the one running (PipeWire's too), else a dummy one
if ! jack_lsp >/dev/null 2>&1; then
    jackd -d dummy -r 48000 -p 256 >/dev/null 2>&1 &
    pids+=($!)
    for _ in $(seq 50); do jack_lsp >/dev/null 2>&1 && break; sleep 0.1; done
fi
sleep 1
# a newer Xvfb puts a monitor of 1280 x 1024 on that screen and keeps the pointer inside it: one of the screen's size
if DISPLAY=$display xrandr 2>/dev/null | grep -q '^screen connected'; then
    DISPLAY=$display xrandr --newmode whole 100 2100 2101 2102 2103 1500 1501 1502 1503
    DISPLAY=$display xrandr --addmode screen whole
    DISPLAY=$display xrandr --output screen --mode whole
fi

# a point of the window's layout at 1x (measured at its default 1024 x 700), clicked at the scale
click() { xdotool mousemove --window "$win" "$(($1 * scale))" "$(($2 * scale))" click 1; sleep "${3:-0.4}"; }
tab() { # the tab bar's labels' centers at 1x
    case $1 in sound) click 519 67 ;; felt) click 653 67 ;; mics) click 686 67 ;; esac
}
key() { click "$(($1 * 179 / 10 + 9))" 688 0.12; } # white key n (0: A0), on the strip's lower half

start() { # <instrument folder> [dussek|weidinger]: that standalone with only it, settings of its own
    local inst=$1 prog=${2:-dussek}
    local bin=$repo/plugin/build/bin/$prog name
    name=$([ "$prog" = weidinger ] && echo Weidinger || echo Dussek)
    if [ -n "${app:-}" ]; then kill "$app" 2>/dev/null || true; wait "$app" 2>/dev/null || true; fi
    rm -rf "$tmp/run" && mkdir -p "$tmp/run/home" "$tmp/run/cfg" "$tmp/run/data" "$tmp/run/sys" "$tmp/run/inst"
    ln -s "$repo/instruments/$inst" "$tmp/run/inst/$inst"
    echo "Xft.dpi: $((96 * scale))" > "$tmp/run/home/.Xresources"
    DISPLAY=$display HOME=$tmp/run/home WAYLAND_DISPLAY='' \
        XDG_CONFIG_HOME=$tmp/run/cfg XDG_DATA_HOME=$tmp/run/data XDG_DATA_DIRS=$tmp/run/sys \
        DUSSEK_INSTRUMENTS=$tmp/run/inst PIPEWIRE_PROPS='{ node.autoconnect = false }' DUSSEK_AUTOCONNECT=0 \
        "$bin" >"$tmp/run/log" 2>&1 &
    app=$!
    pids+=("$app")
    win=
    # the previous one waited for above: its window is gone (X may hand its id to this one)
    for _ in $(seq 200); do
        win=$(DISPLAY=$display xdotool search --pid "$app" --name "^$name\$" 2>/dev/null | head -n 1 || true)
        [ -n "$win" ] && break
        sleep 0.1
    done
    [ -n "$win" ] || { cat "$tmp/run/log" >&2; echo "screenshots.sh: no window" >&2; exit 1; }
    sleep 2 # the instrument loads
}
shot() { DISPLAY=$display import -window "$win" "$out/$1.png"; echo "$out/$1.png"; }
# until a region (x y w h at 1x) is drawn in the selection's blue: the felt read off the UI's thread
im=$(command -v magick || echo convert) # ImageMagick 7, or 6 (CI's Ubuntu)
blue() {
    for _ in $(seq 150); do
        d=$(DISPLAY=$display import -window "$win" png:- | $im - -crop "$(($3 * scale))x$(($4 * scale))+$(($1 * scale))+$(($2 * scale))" \
            -format '%[fx:mean.b-mean.r]' info:)
        awk -v d="$d" 'BEGIN { exit !(d > 0.15) }' && return
        sleep 0.2
    done
    echo "screenshots.sh: still waiting at $*" >&2; exit 1
}

export DISPLAY=$display
start grand_a
tab sound; shot grand-sound
tab felt; blue 505 88 40 14; shot grand-felt # the Stiffness chip, selected
tab mics; shot grand-mics
tab sound
click 310 23        # Sustain latch: the pedal held
click 52 686 1      # Keyboard: the strip and its panels
click 248 603 1     # Visualization
for n in 9 16 20 23 25 27 30 34; do key "$n"; done # a chord over five octaves
sleep 0.6
shot grand-visualization

start vibraphone
tab sound; shot vibraphone

# Weidinger: the tabs and the microphone menu at 1x (its window has fewer tabs than Dussek's)
wtab() { case $1 in sound) click 519 67 ;; player) click 566 67 ;; esac; }
mics() { # the Mic position menu's entry: player, close1
    click 280 287 0.6
    case $1 in player) click 200 354 ;; close1) click 200 414 ;; esac
    xdotool mousemove --window "$win" "$((900 * scale))" "$((560 * scale))"; sleep 0.8 # no tooltip in the picture
}
for inst in trumpet horn tenor_trombone bass_trombone tuba clarinet alto_sax; do
    start "$inst" weidinger
    wtab sound; mics player; shot "weidinger-$inst"
    # its card's picture: the two drawings (from above, from the front), the bell as held
    $im "$out/weidinger-$inst.png" -crop "$((454 * scale))x$((208 * scale))+$((12 * scale))+$((56 * scale))" +repage "$out/weidinger-$inst-bell.png"
done
start tenor_trombone weidinger
wtab player; mics player; shot weidinger-player
start horn weidinger
wtab sound; mics close1; shot weidinger-mics

# each one a picture, not an empty window
for f in grand-sound grand-felt grand-mics grand-visualization vibraphone weidinger-trumpet weidinger-horn \
         weidinger-tenor_trombone weidinger-bass_trombone weidinger-tuba weidinger-clarinet weidinger-alto_sax weidinger-player weidinger-mics; do
    sd=$(identify -format '%[fx:standard_deviation]' "$out/$f.png")
    awk -v s="$sd" 'BEGIN { exit !(s > 0.02) }' || { echo "screenshots.sh: $f.png is (nearly) uniform" >&2; exit 1; }
done
