# Runs every test suite that does not need hardware (Windows PowerShell).
$ErrorActionPreference = "Stop"
Set-Location (Join-Path $PSScriptRoot "..")
Write-Host "== generated assets up to date"; python tools/build_web.py --check; if ($LASTEXITCODE) { exit 1 }
Write-Host "== native C++ tests (CMake)"
cmake -S test/native -B build/tests | Out-Null; if ($LASTEXITCODE) { exit 1 }
cmake --build build/tests --config Release; if ($LASTEXITCODE) { exit 1 }
ctest --test-dir build/tests -C Release --output-on-failure; if ($LASTEXITCODE) { exit 1 }
Write-Host "== web tests"; node --test "test/web/*.test.mjs"; if ($LASTEXITCODE) { exit 1 }
Write-Host "== gateway tests"; Push-Location tools/gateway; python -m unittest -q; $r = $LASTEXITCODE; Pop-Location; if ($r) { exit 1 }
if (Get-Command pio -ErrorAction SilentlyContinue) { Write-Host "== firmware build"; pio run -e core2; if ($LASTEXITCODE) { exit 1 } }
Write-Host "All test suites passed."
