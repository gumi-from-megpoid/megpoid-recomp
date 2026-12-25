#!/bin/bash
# What building and testing the Linux versions takes, on Ubuntu 24.04 for ARM (tested) as root: a virtual machine
# will do. Libraries for the other processors come from the main archive.
set -u
export DEBIAN_FRONTEND=noninteractive
if [ ! -f /etc/apt/sources.list.d/x86.sources ]; then
    sed -i '/^Types: deb/a Architectures: arm64' /etc/apt/sources.list.d/ubuntu.sources
    cat > /etc/apt/sources.list.d/x86.sources <<'X'
Types: deb
Architectures: amd64 i386
URIs: http://archive.ubuntu.com/ubuntu
Suites: noble noble-updates noble-security
Components: main universe
Signed-By: /usr/share/keyrings/ubuntu-archive-keyring.gpg
X
fi
dpkg --add-architecture amd64
dpkg --add-architecture i386
apt-get -qq update
apt-get -qq install -y clang lld llvm cmake ninja-build pkg-config python3 mesa-vulkan-drivers vulkan-tools vulkan-validationlayers glslc xvfb x11-utils imagemagick xdotool
for a in arm64 amd64 i386; do
    for p in libc6-dev libgcc-13-dev libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev libxi-dev libxss-dev libxtst-dev libxkbcommon-dev \
             libwayland-dev libdecor-0-dev libpulse-dev libasound2-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev libdrm-dev libgbm-dev libegl-dev; do
        apt-get -qq install -y $p:$a >/tmp/one.log 2>&1 || { echo "not installed: $p:$a"; grep -m2 -E "Depends|Conflicts|E:" /tmp/one.log; }
    done
done
apt-get -qq install -y mesa-vulkan-drivers:amd64 mesa-vulkan-drivers:i386 >/dev/null 2>&1 || echo "no Vulkan drivers for amd64 and i386"
