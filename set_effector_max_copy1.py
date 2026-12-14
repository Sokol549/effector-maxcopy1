#!/usr/bin/env python3
"""
Monolithic script to configure Effector Saver 3 to keep 1 backup copy.
Uses only Python standard library (built-in sqlite3) — no internet or sqlite3.exe required.

Run on Windows as Administrator:
    python set_effector_max_copy1.py
    python set_effector_max_copy1.py --dry-run
    python set_effector_max_copy1.py --mask "1C_Buh*.zip"
"""

from __future__ import annotations

import argparse
import ctypes
import datetime
import os
import re
import shutil
import sqlite3
import subprocess
import sys
import time
from pathlib import Path

DEFAULT_APP_DIR = Path(r"C:\Program Files (x86)\Effector saver 3")
DEFAULT_DATA_DIR = Path(r"C:\ProgramData\Effector saver 3")
DEFAULT_DB_NAME = "fsaver.db"
DEFAULT_ARC_DIR = Path(r"C:\!Archive_DB")
PROCESS_NAMES = ("fagent", "fmanager", "fmonitor")


def is_admin() -> bool:
    if os.name != "nt":
        return True
    try:
        return bool(ctypes.windll.shell32.IsUserAnAdmin())
    except Exception:
        return False


def find_effector_service() -> tuple[str, str] | None:
    """Return (service_name, status) if an Effector/fagent Windows service exists."""
    if os.name != "nt":
        return None
    ps_cmd = (
        "Get-Service -ErrorAction SilentlyContinue | "
        "Where-Object { $_.Name -match 'fagent|effector' -or $_.DisplayName -match 'Effector' } | "
        "Select-Object -First 1 -Property Name, Status | "
        "ForEach-Object { \"$($_.Name)|$($_.Status)\" }"
    )
    res = subprocess.run(
        ["powershell", "-NoProfile", "-Command", ps_cmd],
        capture_output=True,
        text=True,
        check=False,
    )
    out = res.stdout.strip()
    if "|" in out:
        name, status = out.split("|", 1)
        return name.strip(), status.strip()
    return None


def stop_service(name: str) -> None:
    subprocess.run(
        ["sc.exe", "stop", name],
        capture_output=True,
        text=True,
        check=False,
    )
    for _ in range(15):
        res = subprocess.run(
            ["sc.exe", "query", name],
            capture_output=True,
            text=True,
            check=False,
        )
        if "STOPPED" in res.stdout:
            return
        time.sleep(1)


def start_service(name: str) -> bool:
    subprocess.run(
        ["sc.exe", "start", name],
        capture_output=True,
        text=True,
        check=False,
    )
    for _ in range(15):
        res = subprocess.run(
            ["sc.exe", "query", name],
            capture_output=True,
            text=True,
            check=False,
        )
        if "RUNNING" in res.stdout:
            return True
        time.sleep(1)
    return False


def stop_processes() -> None:
    if os.name != "nt":
        return
    for name in PROCESS_NAMES:
        subprocess.run(
            ["taskkill", "/F", "/IM", f"{name}.exe"],
            capture_output=True,
            text=True,
            check=False,
        )
    time.sleep(2)


def running_processes() -> list[str]:
    if os.name != "nt":
        return []
    found: list[str] = []
    res = subprocess.run(
        ["tasklist", "/FO", "CSV", "/NH"],
        capture_output=True,
        text=True,
        check=False,
    )
    text = res.stdout.lower()
    for name in PROCESS_NAMES:
        if f'"{name}.exe"' in text:
            found.append(name)
    return found


def backup_db(db_path: Path, dry_run: bool) -> Path:
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    backup_path = db_path.with_name(f"{db_path.name}.bak-{stamp}")
    if not dry_run:
        shutil.copy2(db_path, backup_path)
        for ext in ("-wal", "-shm"):
            sidecar = db_path.with_name(f"{db_path.name}{ext}")
            if sidecar.exists():
                shutil.copy2(sidecar, backup_path.with_name(f"{backup_path.name}{ext}"))
    return backup_path


def update_max_count(db_path: Path, dry_run: bool) -> tuple[list[tuple], list[tuple]]:
    conn = sqlite3.connect(str(db_path))
    try:
        cur = conn.cursor()
        tables = {
            row[0]
            for row in cur.execute("SELECT name FROM sqlite_master WHERE type='table';").fetchall()
        }
        if "tasks" not in tables:
            raise RuntimeError(
                f"Таблица 'tasks' не найдена в {db_path}. Доступные таблицы: {sorted(tables)}"
            )

        columns = {row[1] for row in cur.execute("PRAGMA table_info(tasks);").fetchall()}
        if "Arhive_MaxCount" not in columns:
            raise RuntimeError(
                f"Колонка 'Arhive_MaxCount' не найдена в таблице 'tasks'. "
                f"Доступные колонки: {sorted(columns)}"
            )

        before = cur.execute("SELECT id, name, Arhive_MaxCount FROM tasks;").fetchall()
        if not dry_run:
            cur.execute("UPDATE tasks SET Arhive_MaxCount = 1;")
            conn.commit()
            after = cur.execute("SELECT id, name, Arhive_MaxCount FROM tasks;").fetchall()
        else:
            after = [(r[0], r[1], 1) for r in before]
        return before, after
    finally:
        conn.close()


def cleanup_archives(arc_dir: Path, pattern: str, dry_run: bool) -> tuple[list[Path], list[Path]]:
    if not arc_dir.exists():
        return [], []
    files = [p for p in arc_dir.glob(pattern) if p.is_file()]
    files.sort(key=lambda p: p.stat().st_mtime, reverse=True)
    keep = files[:1]
    delete = files[1:]
    if not dry_run:
        for p in delete:
            p.unlink()
    return keep, delete


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Настройка Effector Saver 3: хранить 1 копию архива (автономно, без sqlite3.exe)."
    )
    parser.add_argument("--app-dir", type=Path, default=DEFAULT_APP_DIR, help="Папка программы Effector Saver 3")
    parser.add_argument("--db", type=Path, default=DEFAULT_DATA_DIR / DEFAULT_DB_NAME, help="Путь к fsaver.db")
    parser.add_argument("--arc-dir", type=Path, default=DEFAULT_ARC_DIR, help="Папка с .zip архивами")
    parser.add_argument("--mask", default="*.zip", help="Маска архивов для очистки (по умолчанию: *.zip)")
    parser.add_argument("--skip-archive-cleanup", action="store_true", help="Не удалять старые архивы")
    parser.add_argument("--dry-run", action="store_true", help="Показать изменения без правки БД и удаления файлов")
    parser.add_argument("--no-service", action="store_true", help="Не трогать службу/процессы (для тестов)")
    return parser.parse_args()


def main() -> int:
    args = parse_args()

    if os.name == "nt" and not args.no_service and not is_admin():
        print("ОШИБКА: Запустите скрипт от имени Администратора!", file=sys.stderr)
        return 1

    if not args.db.exists():
        print(f"ВНИМАНИЕ: Effector Saver 3 не найден ({args.db} отсутствует). Выход.")
        return 0

    mode = " [DRY-RUN]" if args.dry_run else ""
    print(f"[1/5] Effector Saver 3 обнаружен: {args.db}{mode}")

    # 1. Остановка службы / процессов
    service = None
    if os.name == "nt" and not args.no_service:
        service = find_effector_service()
        if not args.dry_run:
            if service and service[1].lower() == "running":
                stop_service(service[0])
                print(f"[2/5] Служба {service[0]} остановлена.")
            stop_processes()
            print("[2/5] Процессы Effector Saver остановлены.")
        else:
            info = f"служба {service[0]} ({service[1]})" if service else "служба не найдена"
            print(f"[2/5] {mode} Будут остановлены: {info} и процессы {', '.join(PROCESS_NAMES)}")
    else:
        print("[2/5] Управление службой/процессами пропущено.")

    # 2. Бэкап базы
    backup_path = backup_db(args.db, args.dry_run)
    action = "Будет создан бэкап" if args.dry_run else "Бэкап создан"
    print(f"[3/5] {action}: {backup_path}")

    # 3. Правка Arhive_MaxCount = 1
    before, after = update_max_count(args.db, args.dry_run)
    print("[4/5] Arhive_MaxCount:")
    print("  БЫЛО:")
    for row in before:
        print(f"    id={row[0]}, name={row[1]}, Arhive_MaxCount={row[2]}")
    print("  СТАЛО:" if not args.dry_run else "  БУДЕТ:")
    for row in after:
        print(f"    id={row[0]}, name={row[1]}, Arhive_MaxCount={row[2]}")

    # 4. Очистка старых архивов
    if args.skip_archive_cleanup:
        print("[5/5] Очистка архивов пропущена (--skip-archive-cleanup).")
    elif args.arc_dir.exists():
        keep, delete = cleanup_archives(args.arc_dir, args.mask, args.dry_run)
        verb = "Будет удалено" if args.dry_run else "Удалено"
        print(f"[5/5] {verb} архивов по маске '{args.mask}': {len(delete)}")
        for p in delete:
            print(f"    - {p.name}")
        print("  Остаётся:")
        for p in keep:
            print(f"    + {p.name}")
    else:
        print(f"[5/5] Папка архивов не найдена: {args.arc_dir}")

    # 5. Запуск обратно
    if os.name == "nt" and not args.no_service and not args.dry_run:
        if service:
            if start_service(service[0]):
                print(f"\n=== ГОТОВО: служба {service[0]} запущена, хранение 1 копии настроено ===")
            else:
                print(f"ВНИМАНИЕ: служба {service[0]} не запустилась! Проверьте вручную (бэкап: {backup_path}).")
        else:
            fagent = args.app_dir / "fagent.exe"
            if fagent.exists():
                subprocess.Popen([str(fagent)], cwd=str(args.app_dir))
                time.sleep(3)
            procs = running_processes()
            if procs:
                print(f"\n=== ГОТОВО: Effector Saver запущен ({', '.join(procs)}), хранение 1 копии настроено ===")
            else:
                print(f"ВНИМАНИЕ: fagent.exe не запустился! Проверьте вручную (бэкап: {backup_path}).")
    else:
        print("\n=== ГОТОВО ===")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
