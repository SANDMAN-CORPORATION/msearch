#!/bin/sh
# msearch one-shot bootstrapper (POSIX: Linux, Android/Termux, macOS)
# Works whether run inside a clone OR piped via curl (fetches source first).
#
# User-friendly: prints a welcome banner, every step, what is broken vs built,
# and a human-readable summary at the end.
# Developer-friendly: every command's output is streamed through, exit codes are
# explicit, and MSEARCH_SRC / PREFIX are honored for offline or custom installs.
set -u

REPO_URL="https://github.com/Sandman-Corporation/msearch.git"
DEFAULT_DEST="${MSEARCH_SRC:-$HOME/msearch}"

# ---------- color / style (only on a real terminal) ----------
if [ -t 1 ] && [ "${TERM:-}" != "dumb" ] && [ "${NO_COLOR:-}" = "" ]; then
  BOLD=$(printf '\033[1m')
  DIM=$(printf '\033[2m')
  GREEN=$(printf '\033[32m')
  RED=$(printf '\033[31m')
  YELLOW=$(printf '\033[33m')
  CYAN=$(printf '\033[36m')
  MAGENTA=$(printf '\033[35m')
  RESET=$(printf '\033[0m')
else
  BOLD=""; DIM=""; GREEN=""; RED=""; YELLOW=""; CYAN=""; MAGENTA=""; RESET=""
fi

have() { command -v "$1" >/dev/null 2>&1; }

die() {
  printf "%s[ERROR]%s %s\n" "$RED" "$RESET" "$*" >&2
  exit 1
}

info()  { printf "%s==>%s %s\n" "$CYAN" "$RESET" "$*"; }
ok()    { printf "%s[ok]%s   %s\n" "$GREEN" "$RESET" "$*"; }
warn()  { printf "%s[warn]%s %s\n" "$YELLOW" "$RESET" "$*"; }
step()  { printf "%s[%s]%s %s\n" "$MAGENTA" "$1" "$RESET" "$2"; }
note()  { printf "    %s\n" "$*"; }

# ---------- fancy welcome ----------
print_welcome() {
  cat <<EOF
${BOLD}${CYAN}
   ____  ____  ____  ____  ____  ____  ____  ____
  ||m |||s |||e |||a |||r |||c |||h ||| ||
  ||__|||__|||__|||__|||__|||__|||__|||__||
  |/__\|/__\|/__\|/__\|/__\|/__\|/__\|/__\|
${RESET}
${BOLD}msearch${RESET} — a local-first, privacy-respecting AI coding CLI / web research engine.
${DIM}Works on Linux, Android/Termux, macOS, and Windows (MSYS2/MinGW).${RESET}

This bootstrapper will:
  ${BOLD}1${RESET}. locate or fetch the msearch source,
  ${BOLD}2${RESET}. install build dependencies (C11 compiler, sqlite3, libcurl, make, git),
  ${BOLD}3${RESET}. build the ${BOLD}msearch${RESET} binary,
  ${BOLD}4${RESET}. install it onto your PATH so you can just run ${BOLD}msearch${RESET}.

EOF
}

install_deps() {
  if have pkg; then
    step "pkg" "Detected Termux (pkg). Installing dependencies..."
    info "  pkg update -y && pkg install -y clang sqlite libcurl make git"
    pkg update -y
    pkg install -y clang sqlite libcurl make git
  elif have apt-get; then
    step "apt" "Detected Debian/Ubuntu (apt). Installing dependencies..."
    info "  sudo apt-get update -y && sudo apt-get install -y build-essential libsqlite3-dev libcurl4-openssl-dev make git"
    sudo apt-get update -y
    sudo apt-get install -y build-essential libsqlite3-dev libcurl4-openssl-dev make git
  elif have dnf; then
    step "dnf" "Detected Fedora (dnf). Installing dependencies..."
    info "  sudo dnf install -y gcc make sqlite-devel libcurl-devel git"
    sudo dnf install -y gcc make sqlite-devel libcurl-devel git
  elif have pacman; then
    step "pacman" "Detected Arch (pacman). Installing dependencies..."
    info "  sudo pacman -S --noconfirm base-devel sqlite curl make git"
    sudo pacman -S --noconfirm base-devel sqlite curl make git
  elif have brew; then
    step "brew" "Detected macOS (brew). Installing dependencies..."
    info "  brew install sqlite curl make"
    brew install sqlite curl make
  else
    die "no supported package manager (pkg/apt/dnf/pacman/brew). Install a C11 compiler, sqlite3, libcurl, make, git manually."
  fi
}

echo ""
print_welcome

# ---------- Step 1: locate or fetch source ----------
step "1/4" "Locating or fetching msearch source"
if [ -f Makefile ] && [ -d src ]; then
  SRC="$(pwd)"
  ok "using source in: $SRC"
else
  have git || die "git is required to fetch msearch (not inside a clone). Install git, or clone manually: git clone $REPO_URL"
  if [ ! -d "$DEFAULT_DEST/.git" ]; then
    info "fetching msearch into: $DEFAULT_DEST"
    git clone --depth 1 "$REPO_URL" "$DEFAULT_DEST" || die "git clone failed ($REPO_URL)"
  else
    info "using existing clone: $DEFAULT_DEST (pulling latest)"
    git -C "$DEFAULT_DEST" pull --ff-only origin main 2>/dev/null || warn "could not fast-forward; using existing tree"
  fi
  SRC="$DEFAULT_DEST"
fi
cd "$SRC" || die "cannot cd to $SRC"
note "source tree: $SRC"
note "commit: $(git rev-parse --short HEAD 2>/dev/null || echo unknown)"

# ---------- Step 2: ensure build tools ----------
step "2/4" "Ensuring build tools (cc, make)"
missing=""
have make   || missing="$missing make"
have cc     || missing="$missing cc (a C11 compiler)"
if [ -n "$missing" ]; then
  warn "missing build tools:$missing"
  install_deps
fi
have make   || die "make still missing after dependency install."
have cc     || die "C compiler (cc) still missing after dependency install."
ok "make: $(command -v make)"
  CC_BIN="$(command -v cc 2>/dev/null || command -v gcc 2>/dev/null || echo cc)"
  CC_VER="$($CC_BIN --version 2>/dev/null | head -n 1 || echo unknown)"
  ok "cc:    $CC_BIN ($CC_VER)"

# ---------- Step 3: build ----------
step "3/4" "Building msearch"
echo "  make (output streamed below)"
  BUILD_LOG="$(mktemp 2>/dev/null || echo "$HOME/msearch_build.log")"
  if ! make >"$BUILD_LOG" 2>&1; then
    die "build failed. See $BUILD_LOG (tail shown):$(printf '\n')$(tail -n 30 "$BUILD_LOG")"
  fi
  rm -f "$BUILD_LOG"
[ -x "$SRC/msearch" ] || die "build did not produce $SRC/msearch"
ok "binary built: $SRC/msearch"
note "size: $(wc -c < "$SRC/msearch" 2>/dev/null || echo ?) bytes"

# ---------- Step 4: install onto PATH ----------
step "4/4" "Installing msearch onto PATH"
BIN_DIR=""
if [ -n "$PREFIX" ] && [ -d "$PREFIX/bin" ] && [ -w "$PREFIX/bin" ]; then
  BIN_DIR="$PREFIX/bin"                       # Termux
  note "PREFIX=$PREFIX detected (Termux-style)"
elif [ -d /usr/local/bin ] && [ -w /usr/local/bin ]; then
  BIN_DIR="/usr/local/bin"
else
  BIN_DIR="$HOME/.bin"
  mkdir -p "$BIN_DIR" 2>/dev/null || BIN_DIR="$HOME"
fi
ln -sf "$SRC/msearch" "$BIN_DIR/msearch" 2>/dev/null || warn "could not symlink to $BIN_DIR/msearch (install manually)"
if command -v msearch >/dev/null 2>&1 || [ -x "$BIN_DIR/msearch" ]; then
  ok "installed: $BIN_DIR/msearch"
else
  warn "msearch is on disk but not yet on PATH"
fi

# ---------- Summary ----------
echo ""
echo "${BOLD}${GREEN}  msearch installed${RESET}"
echo ""
echo "  ${BOLD}What happened:${RESET}"
echo "    ${DIM}- source:${RESET}     $SRC"
echo "    ${DIM}- binary:${RESET}   $SRC/msearch"
echo "    ${DIM}- PATH link:${RESET}  $BIN_DIR/msearch"
echo "    ${DIM}- commit:${RESET}     $(git rev-parse --short HEAD 2>/dev/null || echo unknown)"
echo ""
echo "  ${BOLD}Get started:${RESET}  ${CYAN}msearch${RESET}"
echo "  ${BOLD}Try:${RESET}          ${CYAN}msearch \"who runs sandman corporation?\"${RESET}"
echo "  ${BOLD}Help:${RESET}         ${CYAN}msearch help${RESET}"
echo "  ${BOLD}Update:${RESET}       ${CYAN}msearch update${RESET}   (pull + rebuild in place)"
echo ""
echo "  ${CYAN}Docs:${RESET} $SRC/docs/USER_GUIDE.md"
echo ""
if command -v msearch >/dev/null 2>&1 || [ -x "$BIN_DIR/msearch" ]; then
  note "To add $BIN_DIR to PATH persistently, run:"
  note "  export PATH=\"$BIN_DIR:\$PATH\""
fi
echo ""
