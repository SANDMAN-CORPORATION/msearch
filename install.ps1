# msearch one-shot bootstrapper (Windows / PowerShell)
# Works whether run inside a clone OR via irm (fetches source first).
#
# User-friendly: prints a welcome banner, every step, what is broken vs built,
# and a human-readable summary at the end.
# Developer-friendly: every command's output streams through, exit codes are
# explicit, and MSEARCH_SRC is honored for offline or custom installs.
$ErrorActionPreference = "Stop"

$RepoUrl = "https://github.com/Sandman-Corporation/msearch.git"
$DefaultDest = if ($env:MSEARCH_SRC) { $env:MSEARCH_SRC } else { "$HOME\msearch" }
function Have($n) { Get-Command $n -ErrorAction SilentlyContinue }
function Die($m) { Write-Host "`n[ERROR] $m" -ForegroundColor Red; exit 1 }
function Info($m) { Write-Host "==> $m" -ForegroundColor Cyan }
function Ok($m)   { Write-Host "[ok]    $m" -ForegroundColor Green }
function Warn($m) { Write-Host "[warn]  $m" -ForegroundColor Yellow }
function Step($n, $m) { Write-Host "[$n] $m" -ForegroundColor Magenta }
function Note($m) { Write-Host "    $m" }

# ---------- fancy welcome ----------
Write-Host ""
Write-Host "   ____  ____  ____  ____  ____  ____  ____  ____" -ForegroundColor Cyan
Write-Host "  ||m |||s |||e |||a |||r |||c |||h ||| ||" -ForegroundColor Cyan
Write-Host "  ||__|||__|||__|||__|||__|||__|||__|||__||" -ForegroundColor Cyan
Write-Host "  |/__\|/__\|/__\|/__\|/__\|/__\|/__\|/__\|" -ForegroundColor Cyan
Write-Host ""
Write-Host "msearch — a local-first, privacy-respecting AI coding CLI / web research engine." -ForegroundColor White
Write-Host "Works on Windows (MSYS2/MinGW), Linux, Android/Termux, and macOS." -ForegroundColor DarkGray
Write-Host ""
Write-Host "This bootstrapper will:" -ForegroundColor White
Write-Host "  1. locate or fetch the msearch source"
Write-Host "  2. install build dependencies (gcc, sqlite3, libcurl, make, git)"
Write-Host "  3. build the msearch binary"
Write-Host "  4. show you how to run msearch"
Write-Host ""

# ---------- Step 1: locate or fetch source ----------
Step "1/4" "Locating or fetching msearch source"
if ((Test-Path Makefile) -and (Test-Path src)) {
  $Src = (Get-Location).Path
  Ok "using source in: $Src"
} else {
  if (-not (Have git)) { Die "git is required to fetch msearch. Install git, or clone manually: git clone $RepoUrl" }
  if (-not (Test-Path "$DefaultDest\.git")) {
    Info "fetching msearch into: $DefaultDest"
    git clone --depth 1 $RepoUrl $DefaultDest | Out-Null || Die "git clone failed ($RepoUrl)"
  } else {
    Info "using existing clone: $DefaultDest (pulling latest)"
    git -C $DefaultDest pull --ff-only origin main 2>$null | Out-Null
  }
  $Src = $DefaultDest
}
Set-Location $Src || Die "cannot cd to $Src"
Note "source tree: $Src"
try { Note "commit: $(git rev-parse --short HEAD 2>$null)" } catch { Note "commit: unknown" }

# ---------- Step 2: ensure build tools ----------
Step "2/4" "Ensuring build tools (gcc, make)"
if (-not (Have make) -or -not (Have gcc)) {
  Warn "missing build tools (gcc / make)."
  if (Have winget) {
    Write-Host ""
    Write-Host "Install the MSYS2 UCRT64 toolchain, then re-run this script from that shell:" -ForegroundColor Cyan
    Write-Host "  winget install -e --id MSYS2.MSYS2" -ForegroundColor Yellow
    Write-Host "  pacman -S --noconfirm mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-sqlite3 mingw-w64-ucrt-x86_64-curl make" -ForegroundColor Yellow
    exit 0
  } elseif (Have choco) {
    Info "installing deps via choco..."
    choco install -y mingw sqlite curl make
  } else {
    Die "install MSYS2 (https://msys2.org) or: winget install MSYS2.MSYS2"
  }
}
if (-not (Have make)) { Die "make still missing after dependency install." }
if (-not (Have gcc))  { Die "C compiler (gcc) still missing after dependency install." }
Ok "make: $(Get-Command make | Select-Object -ExpandProperty Source)"
Ok "gcc:  $(Get-Command gcc | Select-Object -ExpandProperty Source)"

# ---------- Step 3: build ----------
Step "3/4" "Building msearch"
Write-Host "  make (output streamed below)" -ForegroundColor DarkGray
& make
if ($LASTEXITCODE -ne 0) { Die "build failed." }
if (-not (Test-Path "$Src\msearch.exe")) { Die "build did not produce $Src\msearch.exe" }
Ok "binary built: $Src\msearch.exe"

# ---------- Step 4: report ----------
Step "4/4" "Ready"
echo ""
Write-Host "  msearch ready" -ForegroundColor Green
Write-Host ""
Write-Host "  What happened:" -ForegroundColor White
Write-Host "    - source:     $Src" -ForegroundColor DarkGray
Write-Host "    - binary:     $Src\msearch.exe" -ForegroundColor DarkGray
Write-Host "    - commit:     $(git rev-parse --short HEAD 2>$null)" -ForegroundColor DarkGray
Write-Host ""
Write-Host "  Run:    `"& `"$Src\msearch.exe`"`" -ForegroundColor Cyan
Write-Host "  Try:    & `"$Src\msearch.exe`" `"who runs sandman corporation?`"" -ForegroundColor Cyan
Write-Host "  Help:   & `"$Src\msearch.exe`" help" -ForegroundColor Cyan
Write-Host "  Update: & `"$Src\msearch.exe`" update   (pull + rebuild in place)" -ForegroundColor Cyan
Write-Host ""
Write-Host "  Docs:   $Src\docs\USER_GUIDE.md" -ForegroundColor DarkGray
Write-Host ""
