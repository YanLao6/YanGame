[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
$projectRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$sourceRoot = Join-Path $projectRoot '.codex'
$bridgeRoot = Join-Path $projectRoot '.claude'

# 整体目录桥接会自动暴露后续新增的技能，无需维护逐技能映射。
foreach ($directoryName in @('skills', 'commands', 'scripts')) {
    $targetPath = Join-Path $sourceRoot $directoryName
    $bridgePath = Join-Path $bridgeRoot $directoryName
    if (-not (Test-Path -LiteralPath $targetPath -PathType Container)) {
        throw "Missing source directory: $targetPath"
    }
    $existing = Get-Item -LiteralPath $bridgePath -Force -ErrorAction SilentlyContinue
    if ($existing) {
        if ($existing.LinkType -ne 'Junction' -or [System.IO.Path]::GetFullPath([string]$existing.Target) -ne $targetPath) {
            throw "Bridge path contains a different directory or link; preserve its contents before replacing it: $bridgePath"
        }
    }
}

New-Item -ItemType Directory -Path $bridgeRoot -Force | Out-Null
foreach ($directoryName in @('skills', 'commands', 'scripts')) {
    $targetPath = Join-Path $sourceRoot $directoryName
    $bridgePath = Join-Path $bridgeRoot $directoryName
    if (-not (Get-Item -LiteralPath $bridgePath -Force -ErrorAction SilentlyContinue)) {
        New-Item -ItemType Junction -Path $bridgePath -Target $targetPath | Out-Null
    }
    $bridge = Get-Item -LiteralPath $bridgePath -Force
    if ($bridge.LinkType -ne 'Junction' -or [System.IO.Path]::GetFullPath([string]$bridge.Target) -ne $targetPath) {
        throw "Bridge verification failed: $bridgePath"
    }
    [pscustomobject]@{ Bridge = $bridgePath; Source = $bridge.Target }
}

# 客户端需要原生 settings.json；此文件由唯一配置源生成，不单独维护。
$settingsSource = Join-Path $sourceRoot 'bridges/claude-settings.json'
$settingsTarget = Join-Path $bridgeRoot 'settings.json'
Get-Content -LiteralPath $settingsSource -Raw | ConvertFrom-Json | Out-Null
if (-not (Test-Path -LiteralPath $settingsTarget) -or
    (Get-FileHash -LiteralPath $settingsSource).Hash -ne (Get-FileHash -LiteralPath $settingsTarget).Hash) {
    Copy-Item -LiteralPath $settingsSource -Destination $settingsTarget -Force
}
