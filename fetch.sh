#!/bin/bash
# Downloads everything the build needs, at the versions it was made with.
# No game data: that comes from your own disc.
set -e
cd "$(dirname "$0")"; mkdir -p src obj out
get() { # folder, address, commit
  [ -d "$1/.git" ] || git init -q "$1"
  git -C "$1" fetch -q --depth 1 "$2" "$3"
  git -C "$1" checkout -q --detach FETCH_HEAD
  echo "$1 $(git -C "$1" rev-parse --short HEAD)"
}
get src/libctru https://github.com/devkitPro/libctru.git b6a148795aa173d5708ddf8352bc6411c1671fad
get src/citro3d https://github.com/devkitPro/citro3d.git 9f21cf7b380ce6f9e01a0420f19f0763e5443ca7
get src/SDL     https://github.com/libsdl-org/SDL.git fa2c02bb6e21974a89ea9824bc53c9932abe5f9c
get src/cglm    https://github.com/recp/cglm.git 144d1e7c29b3b0c6dede7917a0476cc95248559c
get src/ffmpeg  https://github.com/FFmpeg/FFmpeg.git b08d7969c550a804a59511c7b83f2dd8cc0499b8
if [ ! -d game/.git ]; then
  get game https://github.com/PKpro4/FF2Vita.git a8ecefd60b319aa6e5938d56f3cd330e2a5c81e7
  git -C game apply ../patches/ff2vita-3ds.patch
fi
# makerom packs the .cia
if [ ! -x src/Project_CTR/makerom/bin/makerom ]; then
  get src/Project_CTR https://github.com/3DSGuy/Project_CTR.git refs/tags/makerom-v0.18.4
  make -C src/Project_CTR/makerom deps program >/dev/null
fi
# The banner's model header, from OpenSK-New3DS (see cia/get_banner_header.py)
if [ ! -f cia/banner_cgfx_header.bin ]; then
  mkdir -p src/opensk/engine/app/ctr
  curl -fsSL -o src/opensk/engine/app/ctr/banner93.py \
    https://raw.githubusercontent.com/ponuno/OpenSK-New3DS/0.2/engine/app/ctr/banner93.py
  python3 -I cia/get_banner_header.py src/opensk
fi
echo ready
