# msearch one-shot bootstrapper (Windows / PowerShell)
# Works whether run inside a clone OR via irm (fetches source first).
$ErrorActionPreference = "Stop"

$RepoUrl = "https://github.com/Sandman-Corporation/msearch.git"
$DefaultDest = if ($env:MSEARCH_SRC) { $env:MSEARCH_SRC } else { "$HOME\msearch" }

function Have($n) { Get-Command $n -ErrorAction SilentlyContinue }
function Die($m) { Write-Host "error: $m" -ForegroundColor Red; exit 1 }

Write-Host "== msearch bootstrapper (Windows) =="

# 1. Locate or fetch source.
if ((Test-Path Makefile) -and (Test-Path src)) {
  $Src = (Get-Location).Path
  Write-Host "Using source in: $Src"
} else {
  if (-not (Have git)) { Die "git is required to fetch msearch. Install git, or clone manually: git clone $RepoUrl" }
  if (-not (Test-Path "$DefaultDest\.git")) {
    Write-Host "Fetching msearch into: $DefaultDest"
    git clone --depth 1 $RepoUrl $DefaultDest
  } else {
    Write-Host "Using existing clone: $DefaultDest (pulling latest)"
    git -C $DefaultDest pull --ff-only origin main 2>$null
  }
  $Src = $DefaultDest
}

Set-Location $Src

# 2. Ensure build tools.
if (-not (Have make) -or -not (Have gcc)) {
  if (Have winget) {
    Write-Host "Deps missing. Install MSYS2 UCRT64 toolchain, then re-run from that shell:"
    Write-Host "  winget install -e --id MSYS2.MSYS2"
    Write-Host "  pacman -S --noconfirm mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-sqlite3 mingw-w64-ucrt-x86_64-curl make"
    exit 0
  } elseif (Have choco) {
    Write-Host "Installing deps via choco..."
    choco install -y mingw sqlite curl make
  } else {
    Die "install MSYS2 (https://msys2.org) or: winget install MSYS2.MSYS2"
  }
}

# 3. Build.
Write-Host "Building msearch..."
& make
if ($LASTEXITCODE -ne 0) { Die "build failed." }
if (-not (Test-Path "$Src\msearch.exe")) { Die "build did not produce msearch.exe" }

Write-Host ""
Write-Host "== msearch ready =="
Write-Host "Binary: $Src\msearch.exe"
Write-Host "Run:    `"$Src\msearch.exe`""
Write-Host "Docs:   $Src\docs\USER_GUIDE.md"