#!/usr/bin/env bash
# 为《大唐无双》的 GacRunner.dll 设置 Windows 防火墙规则，阻止它通过 TCP 连接跨服加速节点 [2407:ad80:1013:e001::e001:3d8]:19037。
# 用法：在 Windows 中以管理员身份打开 Git Bash，在本目录执行以下命令。
#   bash dtws-ipv6-workaround.sh                              自动查找游戏并应用持久规则（默认）。
#   bash dtws-ipv6-workaround.sh -Action Apply                创建或更新规则，立即生效情况见输出中的 Enforced。
#   bash dtws-ipv6-workaround.sh -Action Status               查看规则是否存在、是否启用及是否生效。
#   bash dtws-ipv6-workaround.sh -Action Remove               删除本脚本管理的规则。
#   bash dtws-ipv6-workaround.sh -Action Apply -GamePath 'D:\Games\dtws'   手动指定游戏目录，也可填 GacRunner.dll 的完整路径。
#   bash dtws-ipv6-workaround.sh -Action Apply -WhatIf        预览将要做的修改。Remove 也支持 -WhatIf。
#   bash dtws-ipv6-workaround.sh --help                       显示以上用法。
set -euo pipefail

if [[ $# == 1 && ( $1 == --help || $1 == -h ) ]]; then
  sed -n '2,/^set -/s/^# \{0,1\}//p' "$0"
  exit 0
fi

if ! command -v powershell.exe >/dev/null || ! command -v cygpath >/dev/null; then
  echo '请在 Windows 的管理员 Git Bash 中运行此脚本。' >&2
  exit 1
fi

# Windows PowerShell 通过本地脚本文件检查管理员权限并解析原生参数。
work_dir=$(mktemp -d)
trap 'rm -f -- "$work_dir/firewall.ps1"; rmdir -- "$work_dir"' EXIT
cat > "$work_dir/firewall.ps1" <<'POWERSHELL'
#Requires -Version 5.1
#Requires -RunAsAdministrator

[CmdletBinding(SupportsShouldProcess)]
param(
    [ValidateSet('Apply', 'Status', 'Remove')]
    [string]$Action = 'Apply',

    [string]$GamePath
)

$ErrorActionPreference = 'Stop'
$ruleName = 'DTWS-IPv6-Pharos-19037-Test'
$remoteAddress = '2407:ad80:1013:e001::e001:3d8'
$remotePort = '19037'

function Find-GameExecutable {
    param([string[]]$Locations)

    foreach ($location in $Locations) {
        if ([string]::IsNullOrWhiteSpace($location)) { continue }

        $item = Get-Item -LiteralPath $location -ErrorAction SilentlyContinue
        if (-not $item) { continue }

        if (-not $item.PSIsContainer) {
            if ($item.Name -eq 'GacRunner.dll') { return $item.FullName }
            continue
        }

        foreach ($relativePath in @('GacRunner.dll', 'bin\Release\GacRunner.dll', 'dtws\bin\Release\GacRunner.dll')) {
            $candidate = Join-Path $item.FullName $relativePath
            if (Test-Path -LiteralPath $candidate -PathType Leaf) {
                return (Get-Item -LiteralPath $candidate).FullName
            }
        }
    }
}

$rule = Get-NetFirewallRule -Name $ruleName -PolicyStore PersistentStore -ErrorAction SilentlyContinue

if ($Action -eq 'Remove') {
    if (-not $rule) {
        Write-Output 'DTWS IPv6 workaround is already absent.'
    } elseif ($PSCmdlet.ShouldProcess($ruleName, 'Remove DTWS firewall rule')) {
        $rule | Remove-NetFirewallRule
        Write-Output 'DTWS IPv6 workaround removed.'
    }
    return
}

if ($Action -eq 'Apply') {
    if ($PSBoundParameters.ContainsKey('GamePath')) {
        $gameExe = Find-GameExecutable -Locations $GamePath
    } else {
        $runningPaths = @(Get-Process -Name 'GacRunner.dll' -ErrorAction SilentlyContinue |
            ForEach-Object { $_.Path } | Where-Object { $_ } | Select-Object -Unique)
        if ($runningPaths.Count -gt 1) {
            throw 'Multiple game installations are running. Specify the desired installation with -GamePath.'
        }

        $gameExe = Find-GameExecutable -Locations $runningPaths
        if (-not $gameExe -and $env:LOCALAPPDATA) {
            $configPath = Join-Path $env:LOCALAPPDATA 'DTWS\local_path.json'
            if (Test-Path -LiteralPath $configPath -PathType Leaf) {
                try {
                    $config = Get-Content -LiteralPath $configPath -Raw -Encoding UTF8 | ConvertFrom-Json
                    $gameExe = Find-GameExecutable -Locations $config.dtws
                } catch {
                    Write-Verbose "Could not read the launcher installation path: $($_.Exception.Message)"
                }
            }
        }
        if (-not $gameExe) {
            $defaultLocations = foreach ($folder in @(${env:ProgramFiles(x86)}, $env:ProgramFiles)) {
                if ($folder) { Join-Path $folder 'dtws' }
            }
            $gameExe = Find-GameExecutable -Locations $defaultLocations
        }
    }

    if (-not $gameExe) {
        throw 'GacRunner.dll was not found. Start DTWS or specify the installation folder or executable with -GamePath.'
    }

    $settings = @{
        Name          = $ruleName
        PolicyStore   = 'PersistentStore'
        Enabled       = 'True'
        Profile       = 'Any'
        Direction     = 'Outbound'
        Action        = 'Block'
        Program       = $gameExe
        Protocol      = 'TCP'
        RemoteAddress = $remoteAddress
        RemotePort    = $remotePort
    }

    $ruleMatches = $false
    if ($rule) {
        $app = $rule | Get-NetFirewallApplicationFilter
        $address = $rule | Get-NetFirewallAddressFilter
        $port = $rule | Get-NetFirewallPortFilter
        $ruleMatches = $rule.Enabled -eq 'True' -and $rule.Profile -eq 'Any' -and
            $rule.Direction -eq 'Outbound' -and $rule.Action -eq 'Block' -and
            $app.Program -eq $gameExe -and ($address.RemoteAddress -join ',') -eq $remoteAddress -and
            $port.Protocol -in @('TCP', 6) -and ($port.RemotePort -join ',') -eq $remotePort
    }

    if (-not $ruleMatches) {
        if (-not $PSCmdlet.ShouldProcess($gameExe, "Block DTWS TCP connections to [$remoteAddress]:$remotePort")) { return }
        if ($rule) {
            Set-NetFirewallRule @settings
        } else {
            $settings.DisplayName = 'DTWS IPv6 Pharos 19037 test'
            $settings.Description = 'Workaround for one Datang Wushuang cross-server acceleration endpoint.'
            New-NetFirewallRule @settings | Out-Null
        }
        $rule = Get-NetFirewallRule -Name $ruleName -PolicyStore PersistentStore
    }
}

if (-not $rule) {
    Write-Output 'DTWS IPv6 workaround is absent.'
    return
}

$effective = Get-NetFirewallRule -Name $ruleName -PolicyStore ActiveStore -ErrorAction SilentlyContinue
$app = $rule | Get-NetFirewallApplicationFilter
$address = $rule | Get-NetFirewallAddressFilter
$port = $rule | Get-NetFirewallPortFilter
[pscustomobject]@{
    Rule        = $rule.Name
    Enabled     = $rule.Enabled
    Enforced    = [bool]($effective.EnforcementStatus -contains 'Enforced')
    Program     = $app.Program
    Direction   = $rule.Direction
    Action      = $rule.Action
    Protocol    = $port.Protocol
    Remote      = "[$($address.RemoteAddress -join ',')]:$($port.RemotePort -join ',')"
} | Format-List

if ($effective.EnforcementStatus -notcontains 'Enforced') {
    Write-Warning 'The rule is saved, but Windows does not report it as enforced. Check active firewall policies.'
}
POWERSHELL
powershell.exe -NoProfile -ExecutionPolicy RemoteSigned -File "$(cygpath -aw "$work_dir/firewall.ps1")" "$@"
