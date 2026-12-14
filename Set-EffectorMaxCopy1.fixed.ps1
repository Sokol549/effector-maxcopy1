# =====================================================
# Set-EffectorMaxCopy1.ps1
# Настройка Effector Saver 3: хранить 1 копию архива
# Запуск от имени Администратора. Требует интернет (sqlite3).
# =====================================================
$ErrorActionPreference = "Stop"

# --- Проверка прав администратора ---
if (-not ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()
        ).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    Write-Error "Запустите скрипт от имени Администратора!"
    exit 1
}

$AppDir  = "C:\Program Files (x86)\Effector saver 3"
$DataDir = "C:\ProgramData\Effector saver 3"
$Db      = Join-Path $DataDir "fsaver.db"
$Tools   = "C:\!Archive_DB\tools"
$ArcDir  = "C:\!Archive_DB"

# --- 0. Проверка наличия установки ---
if (-not (Test-Path $Db)) {
    Write-Warning "Effector Saver 3 не найден ($Db отсутствует). Выход."
    exit 0
}
Write-Host "[1/6] Effector Saver 3 обнаружен: $AppDir" -ForegroundColor Green

# --- 1. Остановка службы / процессов ---
$service = Get-Service -ErrorAction SilentlyContinue | Where-Object {
    $_.Name -match "fagent|effector" -or $_.DisplayName -match "Effector"
} | Select-Object -First 1

if ($service -and $service.Status -eq "Running") {
    Stop-Service -Name $service.Name -Force
    $service.WaitForStatus("Stopped", "00:00:15")
    Write-Host "[2/6] Служба $($service.Name) остановлена." -ForegroundColor Green
}

Get-Process fagent, fmanager, fmonitor -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Seconds 2
Write-Host "[2/6] Процессы Effector Saver остановлены." -ForegroundColor Green

# --- 2. Резервная копия базы (с меткой времени) ---
$stamp  = Get-Date -Format "yyyyMMdd-HHmmss"
$backup = "$Db.bak-$stamp"
Copy-Item $Db $backup -Force
foreach ($ext in "-wal", "-shm") {
    if (Test-Path "$Db$ext") {
        Copy-Item "$Db$ext" "$backup$ext" -Force
    }
}
Write-Host "[3/6] Бэкап: $backup" -ForegroundColor Green

# --- 3. Получение sqlite3.exe (скачиваем, если нет) ---
$sqliteItem = if (Test-Path $Tools) {
    Get-ChildItem $Tools -Recurse -Filter "sqlite3.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
} else {
    $null
}
if (-not $sqliteItem) {
    New-Item -ItemType Directory -Force $Tools | Out-Null
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    $zipPath = Join-Path $Tools "sqlite.zip"
    Invoke-WebRequest `
        -Uri "https://www.sqlite.org/2024/sqlite-tools-win-x64-3450100.zip" `
        -OutFile $zipPath `
        -UseBasicParsing
    Expand-Archive $zipPath $Tools -Force
    $sqliteItem = Get-ChildItem $Tools -Recurse -Filter "sqlite3.exe" | Select-Object -First 1
}
if (-not $sqliteItem) {
    Write-Error "sqlite3.exe не получен!"
    exit 1
}
$sqlite = $sqliteItem.FullName

# --- 4. Проверка схемы и правка Arhive_MaxCount = 1 ---
$cols = & $sqlite $Db "PRAGMA table_info(tasks);"
if ($LASTEXITCODE -ne 0) {
    Write-Error "Ошибка чтения схемы таблицы tasks (код $LASTEXITCODE)."
    exit 1
}
if (-not ($cols | Select-String -SimpleMatch "|Arhive_MaxCount|")) {
    Write-Error "Колонка Arhive_MaxCount не найдена в таблице tasks! Проверьте схему базы."
    exit 1
}

$before = & $sqlite $Db "SELECT id, name, Arhive_MaxCount FROM tasks;"
if ($LASTEXITCODE -ne 0) { Write-Error "Ошибка SELECT (код $LASTEXITCODE)."; exit 1 }

& $sqlite $Db "UPDATE tasks SET Arhive_MaxCount = 1;"
if ($LASTEXITCODE -ne 0) { Write-Error "Ошибка UPDATE (код $LASTEXITCODE)."; exit 1 }

$after = & $sqlite $Db "SELECT id, name, Arhive_MaxCount FROM tasks;"
if ($LASTEXITCODE -ne 0) { Write-Error "Ошибка проверки SELECT (код $LASTEXITCODE)."; exit 1 }

Write-Host "[4/6] Arhive_MaxCount изменён:" -ForegroundColor Green
Write-Host "  БЫЛО:"
$before | ForEach-Object { Write-Host "    $_" }
Write-Host "  СТАЛО:"
$after | ForEach-Object { Write-Host "    $_" }

# --- 5. Удаление старых копий архива (оставляем последнюю) ---
# ВНИМАНИЕ: если в $ArcDir пишутся архивы от НЕСКОЛЬКИХ разных баз,
# раскомментируйте фильтрацию по маске/подпапке, чтобы не удалить чужие последние копии!
if (Test-Path $ArcDir) {
    $toDelete = Get-ChildItem $ArcDir -File -Filter "*.zip" |
        Sort-Object LastWriteTime -Descending |
        Select-Object -Skip 1

    if ($toDelete) {
        $toDelete | Remove-Item -Force
    }
    Write-Host "[5/6] Старые архивы удалены, осталась 1 копия:" -ForegroundColor Green
    Get-ChildItem $ArcDir -File -Filter "*.zip" | ForEach-Object { Write-Host "  $($_.Name)" }
}

# --- 6. Запуск Effector Saver обратно ---
if ($service) {
    Start-Service -Name $service.Name
    $service.WaitForStatus("Running", "00:00:15")
    Write-Host "[6/6] Служба $($service.Name) запущена." -ForegroundColor Green
    Write-Host "`n=== ГОТОВО: хранение 1 копии настроено ===" -ForegroundColor Cyan
} else {
    Start-Process (Join-Path $AppDir "fagent.exe")
    Start-Sleep -Seconds 3
    $proc = Get-Process fagent, fmanager, fmonitor -ErrorAction SilentlyContinue
    if ($proc) {
        Write-Host "[6/6] Effector Saver запущен: $($proc.Name -join ', ')" -ForegroundColor Green
        Write-Host "`n=== ГОТОВО: хранение 1 копии настроено ===" -ForegroundColor Cyan
    } else {
        Write-Warning "[6/6] fagent не запустился! Проверьте вручную. База не повреждена (бэкап: $backup)."
    }
}
