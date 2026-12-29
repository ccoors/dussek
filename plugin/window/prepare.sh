#!/usr/bin/env bash
# baseview as released, with our patches (../patches/baseview), into window/baseview, where Cargo.toml looks for it.
# From Cargo's own copy where there is one, else from crates.io.
set -eu
cd "$(dirname "$0")"
version=0.4.2
[ -e "baseview/.patched" ] && exit 0
[ -e baseview ] && { echo "window/baseview is there but unfinished: remove it" >&2; exit 1; }
have=$(ls -d "${CARGO_HOME:-$HOME/.cargo}"/registry/src/*/baseview-$version 2>/dev/null | head -1)
if [ -n "$have" ]; then
    cp -r "$have" baseview
else
    mkdir baseview
    curl -fsSL "https://static.crates.io/crates/baseview/baseview-$version.crate" | tar xz -C baseview --strip-components=1
fi
for p in ../patches/baseview/*.patch; do
    patch -s -p1 -d baseview < "$p"
done
touch baseview/.patched
