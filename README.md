# Set-EffectorMaxCopy1

Автономная утилита для настройки **Effector Saver 3** на хранение **1 копии архива** (`Arhive_MaxCount = 1`).

## Файлы
- **`Set-EffectorMaxCopy1.exe`** (в [Releases](../../releases/latest)) — монолитный PE32+ x86-64 бинарник со статически встроенным SQLite3 (1,3 МБ). Не требует интернета, `sqlite3.exe` или Python.
- **`Set-EffectorMaxCopy1.c`** — исходный код на C (Win32 API + SQLite3).
- **`set_effector_max_copy1.py`** — версия на Python (только stdlib).
- **`Set-EffectorMaxCopy1.fixed.ps1`** — исправленный PowerShell-скрипт.
- **`run-effector-maxcopy1.ps1`** — загрузчик: скачивает последний `Set-EffectorMaxCopy1.exe` из Releases и запускает его.

## Быстрый запуск на Windows (PowerShell от имени Администратора)

```powershell
irm https://raw.githubusercontent.com/Sokol549/effector-maxcopy1/main/run-effector-maxcopy1.ps1 | iex
```

Или скачать и запустить локально с параметрами:

```powershell
Set-EffectorMaxCopy1.exe --dry-run
Set-EffectorMaxCopy1.exe
Set-EffectorMaxCopy1.exe --mask "1C_Buh*.zip"
Set-EffectorMaxCopy1.exe --skip-archive-cleanup
```

## Сборка из исходников (MinGW-w64)

```bash
x86_64-w64-mingw32-gcc -O2 -Wall -Wextra -municode -static \
  -I<path-to-sqlite-amalgamation> \
  Set-EffectorMaxCopy1.c <path-to-sqlite-amalgamation>/sqlite3.c \
  -o Set-EffectorMaxCopy1.exe \
  -DSQLITE_THREADSAFE=0 -DSQLITE_OMIT_LOAD_EXTENSION \
  -ladvapi32 -lshell32
```
