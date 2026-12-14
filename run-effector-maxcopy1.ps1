# =====================================================
# run-effector-maxcopy1.ps1
# Скачивает последний Set-EffectorMaxCopy1.exe с GitHub Releases и запускает его.
# Запуск от имени Администратора.
# =====================================================
$ErrorActionPreference = "Stop"

if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
        ).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Write-Error "Запустите PowerShell от имени Администратора!"
    exit 1
}

[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$Url = "https://github.com/Sokol549/effector-maxcopy1/releases/latest/download/Set-EffectorMaxCopy1.exe"
$Out = Join-Path $env:TEMP "Set-EffectorMaxCopy1.exe"

Write-Host "Скачивание $Url ..." -ForegroundColor Cyan
Invoke-WebRequest -Uri $Url -OutFile $Out -UseBasicParsing

Write-Host "Запуск $Out $args" -ForegroundColor Green
& $Out @args
exit $LASTEXITCODE
