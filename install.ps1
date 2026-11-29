# msearch one-shot bootstrapper (Windows / PowerShell)
# Installs build deps via winget, builds msearch, prints next steps.
$ErrorActionPreference = "Stop"

Write-Host "== msearch bootstrapper (Windows) =="

function Have($n) { Get-Command $n -ErrorAction SilentlyContinue }

if (-not (Have make) -or -not (Have gcc)) {
  if (Have winget) {
    Write-Host "Installing deps via winget..."
    winget install -e --id MSYS2.MSYS2 -h
    Write-Host "Open the MSYS2 UCRT64 shell, then run:"
      Write-Host "  pacman -S --noconfirm mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-sqlite3 mingw-w64-ucrt-x86_64-curl make"
    exit 0
  } elseif (Have choco) {
    Write-Host "Installing deps via choco..."
    choco install -y mingw sqlite curl make
  } else {
    Write-Host "Install MSYS2 (https://msys2.org) or: winget install MSYS2.MSYS2"
    exit 1
  }
}

Write-Host "Building msearch..."
& make
if ($LASTEXITCODE -ne 0) { Write-Host "Build failed."; exit 1 }

Write-Host ""
Write-Host "== msearch ready =="
Write-Host "Run:   .\msearch.exe"
Write-Host 'Try:   .\msearch.exe "what is the WASI component model?"'
Write-Host "Docs:  docs/USER_GUIDE.md"