param(
    [string]$CertificateThumbprint = ""
)

$ErrorActionPreference = "Stop"
$dist = $PSScriptRoot
$source = Join-Path $dist "Installer.cs"
$payload = Join-Path $dist "payload.zip"
$manifest = Join-Path $dist "Installer.manifest"
$output = Join-Path $dist "AbyssMultiplayerInstaller.exe"

if (-not (Test-Path -LiteralPath $source)) { throw "Missing $source" }
if (-not (Test-Path -LiteralPath $payload)) { throw "Missing $payload" }
if (-not (Test-Path -LiteralPath $manifest)) { throw "Missing $manifest" }

$framework = "C:\Windows\Microsoft.NET\Framework64\v4.0.30319"
$csc = Join-Path $framework "csc.exe"
if (-not (Test-Path -LiteralPath $csc)) { throw "Microsoft C# compiler not found: $csc" }

$refs = @(
    "System.dll",
    "System.Core.dll",
    "System.Windows.Forms.dll",
    "System.Drawing.dll",
    "System.IO.Compression.dll",
    "System.IO.Compression.FileSystem.dll"
)
$args = New-Object System.Collections.Generic.List[string]
$args.Add("/nologo")
$args.Add("/t:winexe")
$args.Add("/platform:anycpu")
$args.Add("/optimize+")
$args.Add("/win32manifest:" + $manifest)
$args.Add("/resource:" + $payload + ",payload.zip")
foreach ($reference in $refs) {
    $args.Add("/reference:" + (Join-Path $framework $reference))
}
$args.Add("/out:" + $output)
$args.Add($source)

& $csc $args.ToArray()
if ($LASTEXITCODE -ne 0) { throw "C# build failed with exit code $LASTEXITCODE" }

if ($CertificateThumbprint) {
    $signTool = Get-ChildItem "C:\Program Files (x86)\Windows Kits\10\bin" -Recurse -Filter signtool.exe -ErrorAction SilentlyContinue |
        Where-Object { $_.FullName -like "*\x64\*" } |
        Sort-Object FullName -Descending |
        Select-Object -First 1
    if (-not $signTool) { throw "signtool.exe was not found." }

    & $signTool.FullName sign /fd SHA256 /td SHA256 /tr "http://timestamp.digicert.com" /sha1 $CertificateThumbprint $output
    if ($LASTEXITCODE -ne 0) { throw "Authenticode signing failed with exit code $LASTEXITCODE" }
}

Get-FileHash -LiteralPath $output -Algorithm SHA256
Get-AuthenticodeSignature -LiteralPath $output | Select-Object Status,StatusMessage
