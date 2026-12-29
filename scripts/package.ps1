# cpVICE - makes the release zip from a finished build (run build.cmd first):
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\package.ps1
# Output: build\cpVICE-v<version>-win64.zip with cpVICE.dll, cpVICE.exe and README.txt at the root
# (the launcher's updater reads exactly those names). README.txt is the player guide in
# docs\release\README.txt, not the GitHub README.
#
# Optional code signing (strongly lowers antivirus false alarms): set CPV_SIGN_THUMB to the SHA-1
# thumbprint of a code-signing certificate in your certificate store, or CPV_SIGN_ARGS to the full
# signtool arguments before the file names (for example Azure Trusted Signing's /dlib and /dmdf).
param([string]$Root = (Split-Path -Parent $PSScriptRoot))
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem

$ver = (Select-String -Path (Join-Path $Root 'src\core\version.hpp') -Pattern '#define CPV_VERSION "([^"]+)"').Matches[0].Groups[1].Value
$build = Join-Path $Root 'build'
$files = @('cpVICE.dll', 'cpVICE.exe') | ForEach-Object { Join-Path $build $_ }
foreach ($f in $files) { if (-not (Test-Path $f)) { throw "missing $f - run build.cmd first" } }

# No local folder or user names inside the binaries (ASCII and UTF-16).
$needles = @($Root, $env:USERNAME, $env:USERPROFILE) | Where-Object { $_ -and $_.Length -ge 4 }
foreach ($f in $files) {
  $bytes = [System.IO.File]::ReadAllBytes($f)
  $ascii = [System.Text.Encoding]::ASCII.GetString($bytes)
  $wide = [System.Text.Encoding]::Unicode.GetString($bytes) + [System.Text.Encoding]::Unicode.GetString($bytes, 1, $bytes.Length - 1)
  foreach ($n in $needles) {
    if ($ascii.IndexOf($n, [StringComparison]::OrdinalIgnoreCase) -ge 0 -or $wide.IndexOf($n, [StringComparison]::OrdinalIgnoreCase) -ge 0) {
      throw "$([IO.Path]::GetFileName($f)) contains a local path or user name: $n"
    }
  }
}

# Code signing, when configured.
if ($env:CPV_SIGN_THUMB -or $env:CPV_SIGN_ARGS) {
  $signtool = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\signtool.exe" -ErrorAction SilentlyContinue |
              Sort-Object FullName -Descending | Select-Object -First 1
  if (-not $signtool) { throw 'signtool.exe not found (install the Windows SDK)' }
  $signArgs = if ($env:CPV_SIGN_ARGS) { $env:CPV_SIGN_ARGS -split ' ' } else {
    @('/sha1', $env:CPV_SIGN_THUMB, '/fd', 'SHA256', '/tr', 'http://timestamp.digicert.com', '/td', 'SHA256')
  }
  & $signtool.FullName sign @signArgs @files
  if ($LASTEXITCODE) { throw 'signing failed' }
  Write-Host 'signed cpVICE.dll and cpVICE.exe'
} else {
  Write-Host 'not signed (set CPV_SIGN_THUMB or CPV_SIGN_ARGS to sign)'
}

# Player README: UTF-8 with BOM and CRLF so Notepad shows the accents on every Windows version.
$readme = [System.IO.File]::ReadAllText((Join-Path $Root 'docs\release\README.txt'))
$readme = ($readme -replace "`r`n", "`n") -replace "`n", "`r`n"
$readmeBytes = (New-Object System.Text.UTF8Encoding($true)).GetPreamble() + [System.Text.Encoding]::UTF8.GetBytes($readme)

$zipPath = Join-Path $build "cpVICE-v$ver-win64.zip"
if (Test-Path $zipPath) { Remove-Item $zipPath }
$zip = [System.IO.Compression.ZipFile]::Open($zipPath, 'Create')
try {
  foreach ($f in $files) {
    [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $f, [IO.Path]::GetFileName($f), 'Optimal')
  }
  $e = $zip.CreateEntry('README.txt', 'Optimal')
  $s = $e.Open(); $s.Write($readmeBytes, 0, $readmeBytes.Length); $s.Close()
} finally { $zip.Dispose() }

Write-Host "made $zipPath"
foreach ($f in $files + $zipPath) {
  Write-Host ("  sha256 {0}  {1}" -f (Get-FileHash $f -Algorithm SHA256).Hash.ToLowerInvariant(), [IO.Path]::GetFileName($f))
}
Write-Host 'Before publishing: submit the zip at https://www.microsoft.com/en-us/wdsi/filesubmission (Software developer).'
