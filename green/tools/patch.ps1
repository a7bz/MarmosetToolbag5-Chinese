<#
.SYNOPSIS
    Marmoset Toolbag 5 简体中文语言包 —— 绿色版脚本。

.DESCRIPTION
    只往 Toolbag 安装目录新增三个文件（启动器、运行时 DLL、语言数据），
    不修改 toolbag.exe、不修改 english.txt、不写注册表。
    卸载时按状态文件删除这些文件；若安装前已存在同名文件则还原备份。

    由同目录的 .bat 调用，一般不需要直接运行。
#>
[CmdletBinding()]
param(
    [ValidateSet('install', 'uninstall', 'status', 'shortcut')]
    [string]$Action = 'install',

    [string]$Target = '',

    [switch]$Silent
)

$ErrorActionPreference = 'Stop'

$Script:PayloadNames = @(
    'Toolbag5ChineseLauncher.exe',
    'Toolbag5ChineseRuntime.dll',
    'Toolbag5Chinese.dat'
)
$Script:StateFile = 'chinese_patch.json'
$Script:BackupDir = 'chinese_patch_backup'
$Script:HostExe = 'toolbag.exe'
$Script:ShortcutName = 'Toolbag 5 中文版.lnk'

# ------------------------------------------------------------------ 输出

function Write-Title([string]$Text) {
    Write-Host ''
    Write-Host "  $Text" -ForegroundColor Cyan
    Write-Host ('  ' + ('-' * ($Text.Length + 2))) -ForegroundColor DarkGray
}

function Write-Ok([string]$Text)   { Write-Host "  [完成] $Text" -ForegroundColor Green }
function Write-Info([string]$Text) { Write-Host "  $Text" }
function Write-Warn([string]$Text) { Write-Host "  [注意] $Text" -ForegroundColor Yellow }
function Write-Err([string]$Text)  { Write-Host "  [错误] $Text" -ForegroundColor Red }

function Pause-IfInteractive {
    if (-not $Silent) {
        Write-Host ''
        Read-Host '  按回车键退出' | Out-Null
    }
}

# ------------------------------------------------------------------ 定位安装目录

function Get-CandidateDirs {
    $seen = New-Object System.Collections.Generic.HashSet[string]
    $out = New-Object System.Collections.Generic.List[string]

    function Add-Candidate([string]$dir) {
        if ([string]::IsNullOrWhiteSpace($dir)) { return }
        $full = $dir.Trim().Trim('"').TrimEnd('\', '/')
        if (-not $seen.Add($full.ToLowerInvariant())) { return }
        if (Test-Path (Join-Path $full $Script:HostExe)) { $out.Add($full) }
    }

    # 1. 卸载信息里记录的安装位置
    $uninstallRoots = @(
        'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall',
        'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall',
        'HKCU:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall'
    )
    foreach ($root in $uninstallRoots) {
        if (-not (Test-Path $root)) { continue }
        Get-ChildItem $root -ErrorAction SilentlyContinue | ForEach-Object {
            $props = Get-ItemProperty $_.PSPath -ErrorAction SilentlyContinue
            if (-not $props) { return }
            if ($props.DisplayName -notlike '*Toolbag*') { return }
            if ($props.InstallLocation) { Add-Candidate $props.InstallLocation }
            if ($props.DisplayIcon) {
                $icon = $props.DisplayIcon -replace '^"', '' -replace '",.*$', ''
                Add-Candidate (Split-Path -Parent $icon)
            }
        }
    }

    # 2. Program Files 下的常见布局
    foreach ($base in @($env:ProgramFiles, ${env:ProgramFiles(x86)})) {
        if (-not $base) { continue }
        $root = Join-Path $base 'Marmoset'
        if (-not (Test-Path $root)) { continue }
        Add-Candidate $root
        Get-ChildItem $root -Directory -ErrorAction SilentlyContinue | ForEach-Object {
            Add-Candidate $_.FullName
        }
        Get-ChildItem $root -Directory -ErrorAction SilentlyContinue | ForEach-Object {
            Get-ChildItem $_.FullName -Directory -ErrorAction SilentlyContinue | ForEach-Object {
                Add-Candidate $_.FullName
            }
        }
    }

    return $out
}

function Resolve-Target {
    if ($Target) {
        $p = $Target.Trim('"').TrimEnd('\', '/')
        if (Test-Path (Join-Path $p $Script:HostExe)) { return $p }
        throw "指定的目录里没有 $($Script:HostExe)：$p"
    }

    $candidates = @(Get-CandidateDirs)
    if ($candidates.Count -eq 1) { return $candidates[0] }
    if ($candidates.Count -gt 1) {
        Write-Info '找到多个可能的安装目录：'
        for ($i = 0; $i -lt $candidates.Count; $i++) {
            Write-Info ("    [{0}] {1}" -f ($i + 1), $candidates[$i])
        }
        if ($Silent) { return $candidates[0] }
        $pick = Read-Host "  请选择 [1-$($candidates.Count)]，直接回车使用第 1 个"
        if ([string]::IsNullOrWhiteSpace($pick)) { return $candidates[0] }
        $n = 0
        if ([int]::TryParse($pick, [ref]$n) -and $n -ge 1 -and $n -le $candidates.Count) {
            return $candidates[$n - 1]
        }
        return $candidates[0]
    }

    if ($Silent) { throw '没有找到 Toolbag 5 安装目录。' }

    Write-Warn '没有自动找到 Toolbag 5 安装目录。'
    $manual = Read-Host '  请粘贴安装目录路径（包含 toolbag.exe）'
    $manual = $manual.Trim('"').TrimEnd('\', '/')
    if (-not (Test-Path (Join-Path $manual $Script:HostExe))) {
        throw "该目录里没有 $($Script:HostExe)：$manual"
    }
    return $manual
}

function Get-InstalledTargets {
    $found = New-Object System.Collections.Generic.List[string]
    foreach ($dir in @(Get-CandidateDirs)) {
        if (Test-Path (Join-Path $dir $Script:StateFile)) { $found.Add($dir) }
    }
    # 脚本所在目录本身也可能是安装目录（把绿色版直接解压进安装目录的情况）
    $here = Split-Path -Parent (Split-Path -Parent $PSCommandPath)
    if ((Test-Path (Join-Path $here $Script:StateFile)) -and -not $found.Contains($here)) {
        $found.Add($here)
    }
    return $found
}

# ------------------------------------------------------------------ 状态文件

function Write-State([string]$Dir, $Records) {
    $payload = [ordered]@{
        version = 1
        target  = $Dir
        files   = @($Records | ForEach-Object {
            [ordered]@{ name = $_.name; existed = [bool]$_.existed }
        })
    }
    $json = $payload | ConvertTo-Json -Depth 5
    $path = Join-Path $Dir $Script:StateFile
    [System.IO.File]::WriteAllText($path, $json, (New-Object System.Text.UTF8Encoding($false)))
}

function Read-State([string]$Dir) {
    $path = Join-Path $Dir $Script:StateFile
    if (-not (Test-Path $path)) { return $null }
    try {
        return (Get-Content $path -Raw -Encoding UTF8 | ConvertFrom-Json)
    } catch {
        return $null
    }
}

# ------------------------------------------------------------------ 快捷方式

function New-DesktopShortcut([string]$Dir) {
    $desktop = [Environment]::GetFolderPath('DesktopDirectory')
    $link = Join-Path $desktop $Script:ShortcutName
    $exe = Join-Path $Dir 'Toolbag5ChineseLauncher.exe'

    $shell = New-Object -ComObject WScript.Shell
    $sc = $shell.CreateShortcut($link)
    $sc.TargetPath = $exe
    $sc.WorkingDirectory = $Dir
    $sc.IconLocation = (Join-Path $Dir $Script:HostExe) + ',0'
    $sc.Description = 'Marmoset Toolbag 5（简体中文界面）'
    $sc.Save()
    return $link
}

# ------------------------------------------------------------------ 动作

function Invoke-Install {
    Write-Title 'Marmoset Toolbag 5 简体中文语言包 —— 安装'

    $dir = Resolve-Target
    Write-Info "安装目录：$dir"

    $root = Split-Path -Parent (Split-Path -Parent $PSCommandPath)
    $payloadDir = Join-Path $root 'payload'
    if (-not (Test-Path $payloadDir)) { $payloadDir = $root }

    foreach ($name in $Script:PayloadNames) {
        if (-not (Test-Path (Join-Path $payloadDir $name))) {
            throw "语言包文件不完整，缺少 $name。请重新解压绿色版压缩包。"
        }
    }
    if (-not (Test-Path (Join-Path $dir 'data\text\english.txt'))) {
        throw "该目录看起来不是完整的 Toolbag 5 安装目录（缺少 data\text\english.txt）。"
    }

    # 运行中的程序会锁住 DLL，先提示退出
    if (Get-Process -Name 'toolbag' -ErrorAction SilentlyContinue) {
        Write-Warn 'Toolbag 正在运行，请先关闭程序。'
        if (-not $Silent) {
            Read-Host '  关闭后按回车继续' | Out-Null
        }
        if (Get-Process -Name 'toolbag' -ErrorAction SilentlyContinue) {
            throw 'Toolbag 仍在运行，已中止安装。'
        }
    }

    # 已有安装记录则先清理，避免同名文件残留
    if (Test-Path (Join-Path $dir $Script:StateFile)) {
        Write-Info '检测到已安装的语言包，先清理旧文件…'
        Invoke-Uninstall -Dir $dir -Quiet
    }

    $backup = Join-Path $dir $Script:BackupDir
    New-Item -ItemType Directory -Force -Path $backup | Out-Null

    $records = @()
    foreach ($name in $Script:PayloadNames) {
        $dest = Join-Path $dir $name
        $existed = Test-Path $dest
        if ($existed) {
            Copy-Item $dest (Join-Path $backup $name) -Force
        }
        Copy-Item (Join-Path $payloadDir $name) $dest -Force
        $records += [pscustomobject]@{ name = $name; existed = $existed }
        Write-Info "  写入 $name"
    }

    Write-State $dir $records

    try {
        $link = New-DesktopShortcut $dir
        Write-Info "  创建快捷方式：$link"
    } catch {
        Write-Warn "快捷方式创建失败（不影响使用）：$($_.Exception.Message)"
    }

    Write-Ok '安装完成。'
    Write-Host ''
    Write-Info '以后请用桌面上的「Toolbag 5 中文版」启动，'
    Write-Info '直接运行 toolbag.exe 仍然是英文界面。'
    Pause-IfInteractive
}

function Invoke-Uninstall {
    param(
        [string]$Dir = '',
        [switch]$Quiet
    )

    if (-not $Quiet) { Write-Title 'Marmoset Toolbag 5 简体中文语言包 —— 卸载' }

    if (-not $Dir) {
        $targets = @(Get-InstalledTargets)
        if ($targets.Count -eq 0) {
            if (-not $Quiet) {
                Write-Warn '没有找到已安装的语言包。'
                Pause-IfInteractive
            }
            return
        }
        $Dir = $targets[0]
        if ($targets.Count -gt 1 -and -not $Silent) {
            Write-Info '找到多个安装位置：'
            for ($i = 0; $i -lt $targets.Count; $i++) {
                Write-Info ("    [{0}] {1}" -f ($i + 1), $targets[$i])
            }
            $pick = Read-Host "  请选择 [1-$($targets.Count)]，直接回车使用第 1 个"
            $n = 0
            if ([int]::TryParse($pick, [ref]$n) -and $n -ge 1 -and $n -le $targets.Count) {
                $Dir = $targets[$n - 1]
            }
        }
    }

    if (-not $Quiet) { Write-Info "安装目录：$Dir" }

    $state = Read-State $Dir
    $backup = Join-Path $Dir $Script:BackupDir

    if ($state -and $state.files) {
        foreach ($rec in $state.files) {
            $dest = Join-Path $Dir $rec.name
            $saved = Join-Path $backup $rec.name
            try {
                if ($rec.existed -and (Test-Path $saved)) {
                    Copy-Item $saved $dest -Force
                    if (-not $Quiet) { Write-Info "  还原 $($rec.name)" }
                } elseif (Test-Path $dest) {
                    Remove-Item $dest -Force
                    if (-not $Quiet) { Write-Info "  删除 $($rec.name)" }
                }
            } catch {
                Write-Warn "无法处理 $($rec.name)：$($_.Exception.Message)"
            }
        }
    } else {
        foreach ($name in $Script:PayloadNames) {
            $dest = Join-Path $Dir $name
            if (Test-Path $dest) {
                try {
                    Remove-Item $dest -Force
                    if (-not $Quiet) { Write-Info "  删除 $name" }
                } catch {
                    Write-Warn "无法删除 $name：$($_.Exception.Message)"
                }
            }
        }
    }

    if (Test-Path $backup) {
        Remove-Item $backup -Recurse -Force -ErrorAction SilentlyContinue
    }
    Remove-Item (Join-Path $Dir $Script:StateFile) -Force -ErrorAction SilentlyContinue

    $link = Join-Path ([Environment]::GetFolderPath('DesktopDirectory')) $Script:ShortcutName
    Remove-Item $link -Force -ErrorAction SilentlyContinue

    if (-not $Quiet) {
        Write-Ok '卸载完成。toolbag.exe 与 english.txt 从未被修改，现已恢复英文界面。'
        Pause-IfInteractive
    }
}

function Invoke-Status {
    Write-Title 'Marmoset Toolbag 5 简体中文语言包 —— 状态'

    if ($Target) {
        $targets = @($Target.Trim('"').TrimEnd('\', '/'))
    } else {
        $targets = @(Get-InstalledTargets)
    }

    if ($targets.Count -eq 0) {
        Write-Info '当前没有安装语言包。'
        Write-Host ''
        $all = @(Get-CandidateDirs)
        if ($all.Count -gt 0) {
            Write-Info '检测到的 Toolbag 安装目录：'
            foreach ($d in $all) { Write-Info "    $d" }
        } else {
            Write-Info '也没有找到 Toolbag 5 安装目录。'
        }
        Pause-IfInteractive
        return
    }

    foreach ($dir in $targets) {
        Write-Info "安装目录：$dir"
        foreach ($name in $Script:PayloadNames) {
            $dest = Join-Path $dir $name
            $mark = if (Test-Path $dest) { '存在' } else { '缺失' }
            Write-Info ("    {0,-32} {1}" -f $name, $mark)
        }

        $dat = Join-Path $dir 'Toolbag5Chinese.dat'
        if (Test-Path $dat) {
            $mb = [math]::Round((Get-Item $dat).Length / 1KB, 1)
            Write-Info "    语言数据：$mb KB"
        }

        $log = Join-Path $dir 'Toolbag5ChineseRuntime.log'
        if (Test-Path $log) {
            Write-Info "    运行日志：$log"
            $last = Get-Content $log -Tail 4 -Encoding UTF8 -ErrorAction SilentlyContinue
            foreach ($line in $last) { Write-Info "      $line" }
        }
    }

    Write-Host ''
    Write-Info '用桌面「Toolbag 5 中文版」启动即为中文；运行 toolbag.exe 为英文。'
    Pause-IfInteractive
}

function Invoke-Shortcut {
    Write-Title '创建桌面快捷方式'

    $targets = @(Get-InstalledTargets)
    if ($targets.Count -eq 0) {
        Write-Warn '请先安装语言包。'
        Pause-IfInteractive
        return
    }

    $link = New-DesktopShortcut $targets[0]
    Write-Ok "已创建：$link"
    Pause-IfInteractive
}

# ------------------------------------------------------------------ 入口

try {
    switch ($Action) {
        'install'   { Invoke-Install }
        'uninstall' { Invoke-Uninstall -Dir $Target }
        'status'    { Invoke-Status }
        'shortcut'  { Invoke-Shortcut }
    }
} catch {
    Write-Host ''
    Write-Err $_.Exception.Message
    Pause-IfInteractive
    exit 1
}
