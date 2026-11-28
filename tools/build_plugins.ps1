# 一键编译全部插件
# 用法：powershell -ExecutionPolicy Bypass -File tools\build_plugins.ps1
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root

$gpp = 'E:\LL\CodeDuel\tools\mingw64\bin\g++.exe'
if (-not (Test-Path $gpp)) { $gpp = 'g++' }

$src = Join-Path $root 'plugins-src'
$files = Get-ChildItem -Path $src -Filter *.cpp -ErrorAction Stop
if ($files.Count -eq 0) { Write-Host 'plugins-src 下没有 .cpp'; exit 1 }

foreach ($f in $files) {
    $id = $f.BaseName
    $outDir = Join-Path $root "plugins\$id"
    New-Item -ItemType Directory -Force -Path $outDir | Out-Null
    $out = Join-Path $outDir 'plugin.dll'

    Write-Host ("编译插件 " + $id + " ...") -ForegroundColor Cyan
    & $gpp -std=c++11 -shared -O2 -static-libgcc -static-libstdc++ `
        -I (Join-Path $root 'include') `
        $f.FullName -o $out -lwinhttp -lws2_32

    if ($LASTEXITCODE -ne 0) {
        Write-Host ("插件 " + $id + " 编译失败") -ForegroundColor Red
        exit 1
    }
    if (-not (Test-Path (Join-Path $outDir 'plugin.json'))) {
        Write-Host ("警告：" + $id + " 缺少 plugin.json") -ForegroundColor Yellow
    }
    Write-Host ("  -> " + $out) -ForegroundColor Green
}

Write-Host "`n全部完成。回到网站 管理 → 插件管理 点「重载全部」即可生效。" -ForegroundColor Green
