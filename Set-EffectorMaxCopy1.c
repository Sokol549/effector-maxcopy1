/*
 * Set-EffectorMaxCopy1.c
 * Monolithic Windows CLI tool to configure Effector Saver 3 to keep 1 backup copy.
 * Links SQLite3 statically — zero external dependencies, no internet required.
 *
 * Build:
 *   x86_64-w64-mingw32-gcc -O2 -Wall -Wextra -municode -static \
 *       Set-EffectorMaxCopy1.c sqlite/sqlite-amalgamation-3550000/sqlite3.c \
 *       -o Set-EffectorMaxCopy1.exe \
 *       -DSQLITE_THREADSAFE=0 -DSQLITE_OMIT_LOAD_EXTENSION \
 *       -ladvapi32 -lshell32
 */

#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "sqlite3.h"

#define DEFAULT_APP_DIR L"C:\\Program Files (x86)\\Effector saver 3"
#define DEFAULT_DB_PATH L"C:\\ProgramData\\Effector saver 3\\fsaver.db"
#define DEFAULT_ARC_DIR L"C:\\!Archive_DB"
#define DEFAULT_MASK    L"*.zip"

static const wchar_t *TARGET_PROCS[] = {
    L"fagent.exe",
    L"fmanager.exe",
    L"fmonitor.exe"
};

typedef struct {
    wchar_t name[MAX_PATH];
    wchar_t full_path[MAX_PATH * 2];
    ULARGE_INTEGER mtime;
} FileEntry;

static char *wide_to_utf8(const wchar_t *ws) {
    int len = WideCharToMultiByte(CP_UTF8, 0, ws, -1, NULL, 0, NULL, NULL);
    if (len <= 0) return NULL;
    char *buf = (char *)malloc((size_t)len);
    if (!buf) return NULL;
    WideCharToMultiByte(CP_UTF8, 0, ws, -1, buf, len, NULL, NULL);
    return buf;
}

static int file_exists(const wchar_t *path) {
    DWORD attr = GetFileAttributesW(path);
    return (attr != INVALID_FILE_ATTRIBUTES) && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static int dir_exists(const wchar_t *path) {
    DWORD attr = GetFileAttributesW(path);
    return (attr != INVALID_FILE_ATTRIBUTES) && (attr & FILE_ATTRIBUTE_DIRECTORY);
}

static int is_admin(void) {
    BOOL is_member = FALSE;
    SID_IDENTIFIER_AUTHORITY nt_auth = SECURITY_NT_AUTHORITY;
    PSID admin_group = NULL;
    if (AllocateAndInitializeSid(&nt_auth, 2,
                                 SECURITY_BUILTIN_DOMAIN_RID,
                                 DOMAIN_ALIAS_RID_ADMINS,
                                 0, 0, 0, 0, 0, 0, &admin_group)) {
        CheckTokenMembership(NULL, admin_group, &is_member);
        FreeSid(admin_group);
    }
    return is_member ? 1 : 0;
}

static int wcs_contains_ci(const wchar_t *haystack, const wchar_t *needle) {
    if (!haystack || !needle) return 0;
    size_t nlen = wcslen(needle);
    if (nlen == 0) return 1;
    for (const wchar_t *p = haystack; *p; p++) {
        if (_wcsnicmp(p, needle, nlen) == 0) return 1;
    }
    return 0;
}

static int find_effector_service(wchar_t *out_name, size_t out_cap, DWORD *out_state) {
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_ENUMERATE_SERVICE);
    if (!scm) return 0;

    DWORD bytes_needed = 0, count = 0, resume = 0;
    EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32,
                          SERVICE_STATE_ALL, NULL, 0,
                          &bytes_needed, &count, &resume, NULL);
    if (bytes_needed == 0) {
        CloseServiceHandle(scm);
        return 0;
    }

    BYTE *buf = (BYTE *)malloc(bytes_needed);
    if (!buf) {
        CloseServiceHandle(scm);
        return 0;
    }

    int found = 0;
    if (EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32,
                              SERVICE_STATE_ALL, buf, bytes_needed,
                              &bytes_needed, &count, &resume, NULL)) {
        ENUM_SERVICE_STATUS_PROCESSW *services = (ENUM_SERVICE_STATUS_PROCESSW *)buf;
        for (DWORD i = 0; i < count; i++) {
            const wchar_t *sname = services[i].lpServiceName;
            const wchar_t *dname = services[i].lpDisplayName;
            if (wcs_contains_ci(sname, L"fagent") ||
                wcs_contains_ci(sname, L"effector") ||
                wcs_contains_ci(dname, L"effector")) {
                wcsncpy(out_name, sname, out_cap - 1);
                out_name[out_cap - 1] = L'\0';
                *out_state = services[i].ServiceStatusProcess.dwCurrentState;
                found = 1;
                break;
            }
        }
    }

    free(buf);
    CloseServiceHandle(scm);
    return found;
}

static int stop_win_service(const wchar_t *name) {
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    if (!scm) return 0;
    SC_HANDLE svc = OpenServiceW(scm, name, SERVICE_STOP | SERVICE_QUERY_STATUS);
    if (!svc) {
        CloseServiceHandle(scm);
        return 0;
    }

    SERVICE_STATUS status;
    ControlService(svc, SERVICE_CONTROL_STOP, &status);
    int stopped = 0;
    for (int i = 0; i < 15; i++) {
        if (QueryServiceStatus(svc, &status) && status.dwCurrentState == SERVICE_STOPPED) {
            stopped = 1;
            break;
        }
        Sleep(1000);
    }

    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return stopped;
}

static int start_win_service(const wchar_t *name) {
    SC_HANDLE scm = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    if (!scm) return 0;
    SC_HANDLE svc = OpenServiceW(scm, name, SERVICE_START | SERVICE_QUERY_STATUS);
    if (!svc) {
        CloseServiceHandle(scm);
        return 0;
    }

    StartServiceW(svc, 0, NULL);
    SERVICE_STATUS status;
    int running = 0;
    for (int i = 0; i < 15; i++) {
        if (QueryServiceStatus(svc, &status) && status.dwCurrentState == SERVICE_RUNNING) {
            running = 1;
            break;
        }
        Sleep(1000);
    }

    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return running;
}

static void stop_effector_processes(void) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;

    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            for (size_t i = 0; i < sizeof(TARGET_PROCS) / sizeof(TARGET_PROCS[0]); i++) {
                if (_wcsicmp(pe.szExeFile, TARGET_PROCS[i]) == 0) {
                    HANDLE hproc = OpenProcess(PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
                    if (hproc) {
                        TerminateProcess(hproc, 1);
                        CloseHandle(hproc);
                    }
                }
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    Sleep(2000);
}

static int list_running_effector_processes(char *out_buf, size_t out_cap) {
    out_buf[0] = '\0';
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;

    int count = 0;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            for (size_t i = 0; i < sizeof(TARGET_PROCS) / sizeof(TARGET_PROCS[0]); i++) {
                if (_wcsicmp(pe.szExeFile, TARGET_PROCS[i]) == 0) {
                    char *u8 = wide_to_utf8(pe.szExeFile);
                    if (u8) {
                        size_t cur = strlen(out_buf);
                        if (cur > 0 && cur + 2 < out_cap) {
                            strcat(out_buf, ", ");
                            cur += 2;
                        }
                        if (cur + strlen(u8) < out_cap) {
                            strcat(out_buf, u8);
                        }
                        free(u8);
                    }
                    count++;
                }
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return count;
}

static int cmp_file_entry_desc(const void *a, const void *b) {
    const FileEntry *fa = (const FileEntry *)a;
    const FileEntry *fb = (const FileEntry *)b;
    if (fa->mtime.QuadPart < fb->mtime.QuadPart) return 1;
    if (fa->mtime.QuadPart > fb->mtime.QuadPart) return -1;
    return 0;
}

static int make_db_backup(const wchar_t *db_path, wchar_t *out_backup, size_t cap, int dry_run) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    _snwprintf(out_backup, cap, L"%ls.bak-%04d%02d%02d-%02d%02d%02d",
               db_path, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    out_backup[cap - 1] = L'\0';

    if (dry_run) return 1;

    if (!CopyFileW(db_path, out_backup, FALSE)) {
        return 0;
    }

    const wchar_t *exts[] = { L"-wal", L"-shm" };
    for (int i = 0; i < 2; i++) {
        wchar_t src[MAX_PATH * 2];
        wchar_t dst[MAX_PATH * 2];
        _snwprintf(src, MAX_PATH * 2, L"%ls%ls", db_path, exts[i]);
        _snwprintf(dst, MAX_PATH * 2, L"%ls%ls", out_backup, exts[i]);
        if (file_exists(src)) {
            CopyFileW(src, dst, FALSE);
        }
    }
    return 1;
}

static int check_table_exists(sqlite3 *db, const char *table_name) {
    sqlite3_stmt *stmt = NULL;
    const char *sql = "SELECT 1 FROM sqlite_master WHERE type='table' AND name=? LIMIT 1;";
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(stmt, 1, table_name, -1, SQLITE_STATIC);
    int exists = (sqlite3_step(stmt) == SQLITE_ROW);
    sqlite3_finalize(stmt);
    return exists;
}

static int check_column_exists(sqlite3 *db, const char *col_name) {
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, "PRAGMA table_info(tasks);", -1, &stmt, NULL) != SQLITE_OK) return 0;
    int exists = 0;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const unsigned char *cname = sqlite3_column_text(stmt, 1);
        if (cname && _stricmp((const char *)cname, col_name) == 0) {
            exists = 1;
            break;
        }
    }
    sqlite3_finalize(stmt);
    return exists;
}

static void print_tasks(sqlite3 *db, int force_one) {
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, "SELECT id, name, Arhive_MaxCount FROM tasks;", -1, &stmt, NULL) != SQLITE_OK) {
        printf("    (не удалось прочитать строки: %s)\n", sqlite3_errmsg(db));
        return;
    }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        int id = sqlite3_column_int(stmt, 0);
        const unsigned char *name = sqlite3_column_text(stmt, 1);
        int val = force_one ? 1 : sqlite3_column_int(stmt, 2);
        printf("    id=%d, name=%s, Arhive_MaxCount=%d\n", id, name ? (const char *)name : "", val);
    }
    sqlite3_finalize(stmt);
}

static void print_usage(void) {
    printf(
        "Set-EffectorMaxCopy1.exe - Настройка Effector Saver 3 (хранение 1 копии архива)\n"
        "Автономный монолитный exe со встроенным SQLite3.\n\n"
        "Использование:\n"
        "  Set-EffectorMaxCopy1.exe [параметры]\n\n"
        "Параметры:\n"
        "  --app-dir <путь>        Папка программы (по умолчанию: C:\\Program Files (x86)\\Effector saver 3)\n"
        "  --db <путь>             Путь к fsaver.db (по умолчанию: C:\\ProgramData\\Effector saver 3\\fsaver.db)\n"
        "  --arc-dir <путь>        Папка с архивами (по умолчанию: C:\\!Archive_DB)\n"
        "  --mask <маска>          Маска файлов для очистки (по умолчанию: *.zip)\n"
        "  --skip-archive-cleanup  Не удалять старые архивы\n"
        "  --dry-run               Только показать изменения без правки БД и удаления файлов\n"
        "  --no-service            Не трогать службы и процессы (для тестов)\n"
        "  --help                  Показать эту справку\n"
    );
}

int wmain(int argc, wchar_t **argv) {
    SetConsoleOutputCP(CP_UTF8);

    const wchar_t *app_dir = DEFAULT_APP_DIR;
    const wchar_t *db_path = DEFAULT_DB_PATH;
    const wchar_t *arc_dir = DEFAULT_ARC_DIR;
    const wchar_t *mask = DEFAULT_MASK;
    int dry_run = 0;
    int skip_cleanup = 0;
    int no_service = 0;

    for (int i = 1; i < argc; i++) {
        if (wcscmp(argv[i], L"--help") == 0 || wcscmp(argv[i], L"-h") == 0 || wcscmp(argv[i], L"/?") == 0) {
            print_usage();
            return 0;
        } else if (wcscmp(argv[i], L"--dry-run") == 0) {
            dry_run = 1;
        } else if (wcscmp(argv[i], L"--skip-archive-cleanup") == 0) {
            skip_cleanup = 1;
        } else if (wcscmp(argv[i], L"--no-service") == 0) {
            no_service = 1;
        } else if (wcscmp(argv[i], L"--app-dir") == 0 && i + 1 < argc) {
            app_dir = argv[++i];
        } else if (wcscmp(argv[i], L"--db") == 0 && i + 1 < argc) {
            db_path = argv[++i];
        } else if (wcscmp(argv[i], L"--arc-dir") == 0 && i + 1 < argc) {
            arc_dir = argv[++i];
        } else if (wcscmp(argv[i], L"--mask") == 0 && i + 1 < argc) {
            mask = argv[++i];
        } else {
            char *u = wide_to_utf8(argv[i]);
            fprintf(stderr, "Неизвестный параметр: %s\n", u ? u : "?");
            free(u);
            print_usage();
            return 1;
        }
    }

    if (!no_service && !is_admin()) {
        fprintf(stderr, "ОШИБКА: Запустите программу от имени Администратора!\n");
        return 1;
    }

    char *db_u8 = wide_to_utf8(db_path);
    if (!file_exists(db_path)) {
        printf("ВНИМАНИЕ: Effector Saver 3 не найден (%s отсутствует). Выход.\n", db_u8 ? db_u8 : "");
        free(db_u8);
        return 0;
    }

    printf("[1/5] Effector Saver 3 обнаружен: %s%s\n", db_u8 ? db_u8 : "", dry_run ? " [DRY-RUN]" : "");

    /* --- 2. Остановка службы / процессов --- */
    wchar_t svc_name[MAX_PATH] = {0};
    DWORD svc_state = 0;
    int has_service = 0;

    if (!no_service) {
        has_service = find_effector_service(svc_name, MAX_PATH, &svc_state);
        if (dry_run) {
            if (has_service) {
                char *su = wide_to_utf8(svc_name);
                printf("[2/5] [DRY-RUN] Будет остановлена служба %s и процессы fagent/fmanager/fmonitor.\n", su ? su : "");
                free(su);
            } else {
                printf("[2/5] [DRY-RUN] Служба не найдена, будут остановлены процессы fagent/fmanager/fmonitor.\n");
            }
        } else {
            if (has_service && svc_state == SERVICE_RUNNING) {
                char *su = wide_to_utf8(svc_name);
                stop_win_service(svc_name);
                printf("[2/5] Служба %s остановлена.\n", su ? su : "");
                free(su);
            }
            stop_effector_processes();
            printf("[2/5] Процессы Effector Saver остановлены.\n");
        }
    } else {
        printf("[2/5] Управление службой/процессами пропущено (--no-service).\n");
    }

    /* --- 3. Бэкап базы --- */
    wchar_t backup_path[MAX_PATH * 2];
    if (!make_db_backup(db_path, backup_path, MAX_PATH * 2, dry_run)) {
        fprintf(stderr, "ОШИБКА: не удалось создать бэкап базы данных!\n");
        free(db_u8);
        return 1;
    }
    char *bak_u8 = wide_to_utf8(backup_path);
    printf("[3/5] %s: %s\n", dry_run ? "Будет создан бэкап" : "Бэкап создан", bak_u8 ? bak_u8 : "");

    /* --- 4. Правка Arhive_MaxCount = 1 --- */
    sqlite3 *db = NULL;
    int open_flags = dry_run ? SQLITE_OPEN_READONLY : SQLITE_OPEN_READWRITE;
    int rc = sqlite3_open_v2(db_u8, &db, open_flags, NULL);
    if (rc != SQLITE_OK) {
        fprintf(stderr, "ОШИБКА открытия БД: %s\n", db ? sqlite3_errmsg(db) : "неизвестно");
        if (db) sqlite3_close(db);
        free(db_u8);
        free(bak_u8);
        return 1;
    }

    if (!check_table_exists(db, "tasks")) {
        fprintf(stderr, "ОШИБКА: таблица 'tasks' не найдена в базе данных!\n");
        sqlite3_close(db);
        free(db_u8);
        free(bak_u8);
        return 1;
    }

    if (!check_column_exists(db, "Arhive_MaxCount")) {
        fprintf(stderr, "ОШИБКА: колонка 'Arhive_MaxCount' не найдена в таблице 'tasks'!\n");
        sqlite3_close(db);
        free(db_u8);
        free(bak_u8);
        return 1;
    }

    printf("[4/5] Arhive_MaxCount:\n");
    printf("  БЫЛО:\n");
    print_tasks(db, 0);

    if (!dry_run) {
        char *errmsg = NULL;
        rc = sqlite3_exec(db, "UPDATE tasks SET Arhive_MaxCount = 1;", NULL, NULL, &errmsg);
        if (rc != SQLITE_OK) {
            fprintf(stderr, "ОШИБКА UPDATE: %s\n", errmsg ? errmsg : sqlite3_errmsg(db));
            sqlite3_free(errmsg);
            sqlite3_close(db);
            free(db_u8);
            free(bak_u8);
            return 1;
        }
        printf("  СТАЛО:\n");
        print_tasks(db, 0);
    } else {
        printf("  БУДЕТ:\n");
        print_tasks(db, 1);
    }

    sqlite3_close(db);
    free(db_u8);

    /* --- 5. Удаление старых архивов --- */
    if (skip_cleanup) {
        printf("[5/5] Очистка архивов пропущена (--skip-archive-cleanup).\n");
    } else if (dir_exists(arc_dir)) {
        wchar_t search_pat[MAX_PATH * 2];
        _snwprintf(search_pat, MAX_PATH * 2, L"%ls\\%ls", arc_dir, mask);
        search_pat[MAX_PATH * 2 - 1] = L'\0';

        WIN32_FIND_DATAW fd;
        HANDLE hfind = FindFirstFileW(search_pat, &fd);
        FileEntry *entries = NULL;
        size_t count = 0, cap = 0;

        if (hfind != INVALID_HANDLE_VALUE) {
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                if (count == cap) {
                    cap = cap ? cap * 2 : 16;
                    FileEntry *tmp = (FileEntry *)realloc(entries, cap * sizeof(FileEntry));
                    if (!tmp) break;
                    entries = tmp;
                }
                wcsncpy(entries[count].name, fd.cFileName, MAX_PATH - 1);
                entries[count].name[MAX_PATH - 1] = L'\0';
                _snwprintf(entries[count].full_path, MAX_PATH * 2, L"%ls\\%ls", arc_dir, fd.cFileName);
                entries[count].full_path[MAX_PATH * 2 - 1] = L'\0';
                entries[count].mtime.LowPart = fd.ftLastWriteTime.dwLowDateTime;
                entries[count].mtime.HighPart = fd.ftLastWriteTime.dwHighDateTime;
                count++;
            } while (FindNextFileW(hfind, &fd));
            FindClose(hfind);
        }

        if (count > 1) {
            qsort(entries, count, sizeof(FileEntry), cmp_file_entry_desc);
        }

        char *mask_u8 = wide_to_utf8(mask);
        size_t del_count = count > 1 ? count - 1 : 0;
        printf("[5/5] %s архивов по маске '%s': %zu\n",
               dry_run ? "Будет удалено" : "Удалено",
               mask_u8 ? mask_u8 : "*.zip", del_count);
        free(mask_u8);

        for (size_t i = 1; i < count; i++) {
            char *fn = wide_to_utf8(entries[i].name);
            if (!dry_run) {
                if (DeleteFileW(entries[i].full_path)) {
                    printf("    - %s\n", fn ? fn : "");
                } else {
                    printf("    ! не удалось удалить: %s (код %lu)\n", fn ? fn : "", GetLastError());
                }
            } else {
                printf("    - %s\n", fn ? fn : "");
            }
            free(fn);
        }
        printf("  Остаётся:\n");
        if (count >= 1) {
            char *fn = wide_to_utf8(entries[0].name);
            printf("    + %s\n", fn ? fn : "");
            free(fn);
        } else {
            printf("    (нет подходящих файлов)\n");
        }
        free(entries);
    } else {
        char *ad = wide_to_utf8(arc_dir);
        printf("[5/5] Папка архивов не найдена: %s\n", ad ? ad : "");
        free(ad);
    }

    /* --- Запуск обратно --- */
    if (!no_service && !dry_run) {
        if (has_service) {
            char *su = wide_to_utf8(svc_name);
            if (start_win_service(svc_name)) {
                printf("\n=== ГОТОВО: служба %s запущена, хранение 1 копии настроено ===\n", su ? su : "");
            } else {
                printf("\nВНИМАНИЕ: служба %s не запустилась! Проверьте вручную (бэкап: %s).\n",
                       su ? su : "", bak_u8 ? bak_u8 : "");
            }
            free(su);
        } else {
            wchar_t fagent_path[MAX_PATH * 2];
            _snwprintf(fagent_path, MAX_PATH * 2, L"%ls\\fagent.exe", app_dir);
            if (file_exists(fagent_path)) {
                STARTUPINFOW si;
                PROCESS_INFORMATION pi;
                ZeroMemory(&si, sizeof(si));
                si.cb = sizeof(si);
                ZeroMemory(&pi, sizeof(pi));
                if (CreateProcessW(fagent_path, NULL, NULL, NULL, FALSE, 0, NULL, app_dir, &si, &pi)) {
                    CloseHandle(pi.hThread);
                    CloseHandle(pi.hProcess);
                }
                Sleep(3000);
            }
            char procs[512];
            if (list_running_effector_processes(procs, sizeof(procs)) > 0) {
                printf("\n=== ГОТОВО: Effector Saver запущен (%s), хранение 1 копии настроено ===\n", procs);
            } else {
                printf("\nВНИМАНИЕ: fagent.exe не запустился! Проверьте вручную (бэкап: %s).\n",
                       bak_u8 ? bak_u8 : "");
            }
        }
    } else {
        printf("\n=== ГОТОВО ===\n");
    }

    free(bak_u8);
    return 0;
}
