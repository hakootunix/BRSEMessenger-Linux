#!/usr/bin/env bash
set -euo pipefail

if command -v apt-get >/dev/null 2>&1; then
  sudo apt-get update
  sudo apt-get install -y build-essential cmake pkg-config libgtk-4-dev libssl-dev libcurl4-openssl-dev dpkg-dev
fi

cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"

PKG_DIR="pkg_deb"
rm -rf "$PKG_DIR"
mkdir -p "$PKG_DIR/DEBIAN" "$PKG_DIR/usr/local/bin" "$PKG_DIR/usr/share/applications"

cp build/brse-messenger "$PKG_DIR/usr/local/bin/brse-messenger"
chmod 755 "$PKG_DIR/usr/local/bin/brse-messenger"

cat << 'CTRL' > "$PKG_DIR/DEBIAN/control"
Package: brse-messenger
Version: 1.0.0
Section: net
Priority: optional
Architecture: amd64
Depends: libgtk-4-1, libssl3, libcurl4
Maintainer: BRSE-LABS <contato@brselabs.com.br>
Description: BRSE Messenger Nativo para Linux (C++23 + GTK4 + AES-256-GCM)
 Cliente corporativo e developer de mensageria criptografada ponta a ponta.
CTRL

cat << 'DESK' > "$PKG_DIR/usr/share/applications/brse-messenger.desktop"
[Desktop Entry]
Name=BRSE Messenger
Comment=Mensageiro Nativo C++23 com E2EE AES-256-GCM
Exec=/usr/local/bin/brse-messenger
Terminal=false
Type=Application
Categories=Network;InstantMessaging;Development;
DESK

dpkg-deb --build "$PKG_DIR" BRSE-Messenger-Linux-amd64-v1.0.0.deb
tar -czf BRSE-Messenger-Linux-x86_64-v1.0.0.tar.gz -C build brse-messenger
rm -rf "$PKG_DIR"
ls -lh BRSE-Messenger-Linux-amd64-v1.0.0.deb BRSE-Messenger-Linux-x86_64-v1.0.0.tar.gz
