#!/bin/sh
# msearch one-shot bootstrapper (POSIX: Linux, Android/Termux, macOS)
# Installs build deps, builds msearch, and prints next steps.
set -e

echo "== msearch bootstrapper =="

have() { command -v "$1" >/dev/null 2>&1; }

install_deps() {
  if have pkg; then
    echo "Detected Termux (pkg)."
    pkg update -y
    pkg install -y clang sqlite libcurl make git
  elif have apt-get; then
    echo "Detected Debian/Ubuntu (apt)."
    sudo apt-get update -y
    sudo apt-get install -y build-essential libsqlite3-dev libcurl4-openssl-dev make git
  elif have dnf; then
    echo "Detected Fedora (dnf)."
    sudo dnf install -y gcc make sqlite-devel libcurl-devel git
  elif have pacman; then
    echo "Detected Arch (pacman)."
    sudo pacman -S --noconfirm base-devel sqlite curl make git
  elif have brew; then
    echo "Detected macOS (brew)."
    brew install sqlite curl make
  else
    echo "No supported package manager found."
    echo "Install manually: a C11 compiler, sqlite3, libcurl, make."
    exit 1
  fi
}

# Install deps only if a build tool is missing.
if ! have make || ! have cc; then
  install_deps
fi

echo "Building msearch..."
make

echo ""
echo "== msearch ready =="
echo "Run:   ./msearch"
echo "Try:   ./msearch \"what is the WASI component model?\""
echo "Docs:  docs/USER_GUIDE.md"
echo "Install globally (optional): make install PREFIX=/usr/local"