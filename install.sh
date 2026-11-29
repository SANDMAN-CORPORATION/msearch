#!/bin/sh
# msearch one-shot bootstrapper (POSIX: Linux, Android/Termux, macOS)
# Works whether run inside a clone OR piped via curl (fetches source first).
set -e

REPO_URL="https://github.com/Sandman-Corporation/msearch.git"
DEFAULT_DEST="${MSEARCH_SRC:-$HOME/msearch}"

have() { command -v "$1" >/dev/null 2>&1; }

die() { echo "error: $*" >&2; exit 1; }

install_deps() {
  if have pkg; then
    echo "Detected Termux (pkg). Installing deps..."
    pkg update -y
    pkg install -y clang sqlite libcurl make git
  elif have apt-get; then
    echo "Detected Debian/Ubuntu (apt). Installing deps..."
    sudo apt-get update -y
    sudo apt-get install -y build-essential libsqlite3-dev libcurl4-openssl-dev make git
  elif have dnf; then
    echo "Detected Fedora (dnf). Installing deps..."
    sudo dnf install -y gcc make sqlite-devel libcurl-devel git
  elif have pacman; then
    echo "Detected Arch (pacman). Installing deps..."
    sudo pacman -S --noconfirm base-devel sqlite curl make git
  elif have brew; then
    echo "Detected macOS (brew). Installing deps..."
    brew install sqlite curl make
  else
    die "no supported package manager (pkg/apt/dnf/pacman/brew). Install a C11 compiler, sqlite3, libcurl, make, git manually."
  fi
}

echo "== msearch bootstrapper =="

# 1. Locate or fetch the source.
if [ -f Makefile ] && [ -d src ]; then
  SRC="$(pwd)"
  echo "Using source in: $SRC"
else
  have git || die "git is required to fetch msearch (not inside a clone). Install git, or clone manually: git clone $REPO_URL"
  if [ ! -d "$DEFAULT_DEST/.git" ]; then
    echo "Fetching msearch into: $DEFAULT_DEST"
    git clone --depth 1 "$REPO_URL" "$DEFAULT_DEST"
  else
    echo "Using existing clone: $DEFAULT_DEST (pulling latest)"
    git -C "$DEFAULT_DEST" pull --ff-only origin main 2>/dev/null || true
  fi
  SRC="$DEFAULT_DEST"
fi

cd "$SRC"

# 2. Ensure build tools.
if ! have make || ! have cc; then
  install_deps
fi
have make || die "make still missing after dependency install."
have cc   || die "C compiler (cc) still missing after dependency install."

# 3. Build.
echo "Building msearch..."
make || die "build failed. See errors above."

[ -x "$SRC/msearch" ] || die "build did not produce $SRC/msearch"

# 4. Install onto PATH so users just type `msearch`.
BIN_DIR=""
if [ -n "$PREFIX" ] && [ -d "$PREFIX/bin" ] && [ -w "$PREFIX/bin" ]; then
  BIN_DIR="$PREFIX/bin"                       # Termux
elif [ -d /usr/local/bin ] && [ -w /usr/local/bin ]; then
  BIN_DIR="/usr/local/bin"
else
  BIN_DIR="$HOME/.bin"
  mkdir -p "$BIN_DIR"
  case ":$PATH:" in
    *":$BIN_DIR:"*) ;;
    *) echo "export PATH=\"$BIN_DIR:\$PATH\"" >> "$HOME/.bashrc" 2>/dev/null || true ;;
  esac
fi
ln -sf "$SRC/msearch" "$BIN_DIR/msearch" 2>/dev/null || true

# 5. Colors (only when stdout is a real terminal).
if [ -t 1 ] && [ "${TERM:-}" != "dumb" ]; then
  G=$'\033[32m'; C=$'\033[36m'; B=$'\033[1m'; Y=$'\033[33m'; R=$'\033[0m'
else
  G=""; C=""; B=""; Y=""; R=""
fi

echo ""
echo "${G}${B}  msearch installed${R}"
echo ""
echo "  ${B}What it is:${R} a local-first web research tool. Ask a question;"
echo "  it searches the web, fetches pages, and builds an offline index."
echo ""
if command -v msearch >/dev/null 2>&1 || [ -x "$BIN_DIR/msearch" ]; then
  echo "  ${G}Get started:${R}  ${C}msearch${R}"
  echo "  ${G}Try:${R}          ${C}msearch \"what is the WASI component model?\"${R}"
  echo "  ${G}Help:${R}         ${C}msearch help${R}"
else
  echo "  ${Y}Add to PATH:${R}  ${C}export PATH=\"$BIN_DIR:\$PATH\"${R}"
  echo "  ${G}Then run:${R}     ${C}msearch${R}"
fi
echo ""
echo "  ${C}Docs:${R} $SRC/docs/USER_GUIDE.md"
echo ""