param(
    [string]$OutputRoot = "$env:USERPROFILE\Desktop",
    [string]$Version = "0.2.0_20260826_r3",
    [string]$SourceDir = "",
    [string]$ConfigPath = "",
    [switch]$IncludeSaperaRuntime
)

$ErrorActionPreference = "Stop"
$repoRoot = Split-Path -Parent $PSScriptRoot
$source = if ($SourceDir) { (Resolve-Path -LiteralPath $SourceDir).Path } else { Join-Path $repoRoot "bin\Release" }
. (Join-Path $PSScriptRoot "pe-imports.ps1")
$saperaImports = @(Get-PeImportedDlls -Path (Join-Path $source "TunnelDetection.exe") |
    Where-Object { $_ -match '^SapClassBasic.*\.dll$' })
if ($saperaImports.Count -ne 1) {
    throw "Expected exactly one Sapera class runtime import; found: $($saperaImports -join ', ')"
}
# These are dedicated Sapera files, plus Intel OpenMP used only by Sapera in
# this release. Keep VC runtimes and Intel image/math libraries used by MVS.
function Test-SaperaRuntimeFile([string]$name) {
    return $name -like 'SapClassBasic*.dll' -or $name -in @(
        'CorApi.dll', 'CorLog.dll', 'CorUtility.dll', 'libiomp5md.dll')
}
$packageName = "TunnelDetection_FieldTrial_$Version"
$destination = Join-Path $OutputRoot $packageName
$zipPath = "$destination.zip"

if (-not (Test-Path -LiteralPath (Join-Path $source "TunnelDetection.exe"))) {
    throw "Release build is missing: $source"
}
if ((Test-Path -LiteralPath $destination) -or (Test-Path -LiteralPath $zipPath)) {
    throw "Refusing to overwrite an existing field package: $destination"
}
if ($ConfigPath) { $ConfigPath = (Resolve-Path -LiteralPath $ConfigPath).Path }

New-Item -ItemType Directory -Path $destination | Out-Null
$filePatterns = @("*.exe", "*.dll", "*.xml", "*.qm")
foreach ($pattern in $filePatterns) {
    Get-ChildItem -LiteralPath $source -Filter $pattern -File | ForEach-Object {
        if ($IncludeSaperaRuntime -or -not (Test-SaperaRuntimeFile $_.Name)) {
            Copy-Item -LiteralPath $_.FullName -Destination $destination
        }
    }
}
foreach ($directoryName in @("generic", "iconengines", "imageformats", "networkinformation",
                              "platforms", "styles", "tls", "translations", "config", "setting")) {
    $directory = Join-Path $source $directoryName
    if (Test-Path -LiteralPath $directory) {
        Copy-Item -LiteralPath $directory -Destination (Join-Path $destination $directoryName) -Recurse
    }
}

# Sapera is installed and managed on the industrial PC by default. Including a
# laptop's CorApi beside the EXE can shadow the runtime used by the site driver.
# Opt-in remains available for a deliberately matched self-contained package.
$saperaRuntime = @(
    (Join-Path $env:windir "System32\$($saperaImports[0])"),
    (Join-Path $env:windir "System32\CorApi.dll"),
    (Join-Path $env:windir "System32\CorUtility.dll"),
    (Join-Path $env:windir "System32\CorLog.dll"),
    (Join-Path $env:windir "System32\libiomp5md.dll")
)
if ($IncludeSaperaRuntime) {
    foreach ($runtime in $saperaRuntime) {
        if (Test-Path -LiteralPath $runtime) { Copy-Item -LiteralPath $runtime -Destination $destination }
    }
}
$hikRuntime = "C:\Program Files (x86)\Common Files\MVS\Runtime\Win64_x64"
if (Test-Path -LiteralPath $hikRuntime) {
    Get-ChildItem -LiteralPath $hikRuntime -File -Filter "*.dll" | ForEach-Object {
        if ($IncludeSaperaRuntime -or -not (Test-SaperaRuntimeFile $_.Name)) {
            Copy-Item -LiteralPath $_.FullName -Destination $destination
        }
    }
}
if ($ConfigPath) { Copy-Item -LiteralPath $ConfigPath -Destination (Join-Path $destination "Config.xml") }
if (Test-Path -LiteralPath (Join-Path $source "BUILD_INFO.json")) {
    Copy-Item -LiteralPath (Join-Path $source "BUILD_INFO.json") -Destination (Join-Path $destination "SOURCE_BUILD_INFO.json")
}

if (-not $IncludeSaperaRuntime) {
    $unexpected = @(Get-ChildItem -LiteralPath $destination -Recurse -File |
        Where-Object { Test-SaperaRuntimeFile $_.Name })
    if ($unexpected.Count) { throw "Unexpected Sapera runtime in system-runtime package: $($unexpected.FullName -join ', ')" }
    # Fail if another bundled component starts depending on a shared file that
    # this policy excludes. The Sapera class import itself is intentionally external.
    foreach ($binary in Get-ChildItem -LiteralPath $destination -Recurse -File |
        Where-Object { $_.Extension -in @('.exe', '.dll') }) {
        foreach ($dependency in Get-PeImportedDlls -Path $binary.FullName) {
            if ((Test-SaperaRuntimeFile $dependency) -and $dependency -notlike 'SapClassBasic*.dll') {
                throw "$($binary.Name) requires excluded $dependency; review the runtime policy before packaging."
            }
        }
    }
}
$msvcRuntime = @(
    "C:\Windows\System32\msvcp140.dll",
    "C:\Windows\System32\vcruntime140.dll",
    "C:\Windows\System32\vcruntime140_1.dll"
)
foreach ($runtime in $msvcRuntime) {
    if (Test-Path -LiteralPath $runtime) { Copy-Item -LiteralPath $runtime -Destination $destination }
}

Copy-Item -LiteralPath (Join-Path $repoRoot "tools\Field_Self_Test.bat") -Destination $destination
Copy-Item -LiteralPath (Join-Path $repoRoot "tools\Run_TunnelDetection_Field.bat") -Destination $destination
Copy-Item -LiteralPath (Join-Path $repoRoot "tools\Collect_Field_Diagnostics.ps1") -Destination $destination
Copy-Item -LiteralPath (Join-Path $repoRoot "FIELD_TRIAL_ZARR.md") -Destination $destination

$gitSha = (& git -C $repoRoot rev-parse HEAD).Trim()
$dirty = if ((& git -C $repoRoot status --porcelain)) { "yes" } else { "no" }
$buildInfo = @"
product=TunnelDetection
version=$Version
build_id=0.2.0-fieldtrial-20260826
source_commit=$gitSha
source_worktree_dirty=$dirty
packaged_at=$(Get-Date -Format o)
source_exe_sha256=$((Get-FileHash -LiteralPath (Join-Path $source 'TunnelDetection.exe') -Algorithm SHA256).Hash)
zarr_format=v3
sapera_runtime=$(if ($IncludeSaperaRuntime) { 'bundled' } else { 'system-installed' })
sapera_required_dll=$($saperaImports[0])
"@
[System.IO.File]::WriteAllText((Join-Path $destination "BUILD_INFO.txt"), $buildInfo,
    [System.Text.UTF8Encoding]::new($false))

$runtimeNote = @"
Sapera runtime policy: $(if ($IncludeSaperaRuntime) { 'bundled' } else { 'system-installed' })
This EXE imports: $($saperaImports[0]) (read from its PE import table).
The industrial PC must provide this exact DLL name and its matching dependencies.
The required DLL name above is read from the packaged executable.
Use the matching Sapera runtime and acquisition driver installed on the industrial PC.
"@
[IO.File]::WriteAllText((Join-Path $destination "SAPERA_RUNTIME.txt"), $runtimeNote,
    [Text.UTF8Encoding]::new($false))

$deploymentNote = @"
现场 Sapera 部署说明

本包$(if ($IncludeSaperaRuntime) { '携带' } else { '不携带' }) DALSA Sapera 运行库。
当前主程序依赖 $($saperaImports[0])，该名称已从包内 EXE 的导入表读取。
现场已安装的 Sapera 运行库和采集卡驱动须提供此 DLL 及其匹配依赖。

请解压到全新的空目录，不要覆盖到原来含 Sapera DLL 的程序目录，以免旧 DLL 残留继续被加载。
退出所有新旧采集程序后，再运行本包。
如果提示缺少 $($saperaImports[0])，请核对现场 Sapera 安装和完整错误提示。
"@
[IO.File]::WriteAllText((Join-Path $destination "现场部署说明.txt"), $deploymentNote,
    [Text.UTF8Encoding]::new($false))

$manifest = @(Get-ChildItem -LiteralPath $destination -Recurse -File | ForEach-Object {
    [PSCustomObject]@{
        path = $_.FullName.Substring($destination.Length + 1).Replace('\', '/')
        sha256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash
    }
}) | ConvertTo-Json -Depth 3
[IO.File]::WriteAllText((Join-Path $destination "FILE_SHA256.json"), $manifest,
    [Text.UTF8Encoding]::new($false))

Compress-Archive -LiteralPath $destination -DestinationPath $zipPath -CompressionLevel Optimal
$hash = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash
Write-Output "PACKAGE=$destination"
Write-Output "ZIP=$zipPath"
Write-Output "SHA256=$hash"
