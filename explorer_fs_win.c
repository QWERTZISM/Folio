/* Windows implementation of explorer_fs.h. Same contract as explorer_fs.c
 * (no-replace create/rename/duplicate, delete of files and empty folders),
 * built on path-based Win32 calls because Windows has no *at() family. */
#include "explorer_fs.h"
#include <windows.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int set_errno_from_win(void)
{
    switch (GetLastError()) {
    case ERROR_FILE_EXISTS:
    case ERROR_ALREADY_EXISTS: errno = EEXIST; break;
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND: errno = ENOENT; break;
    case ERROR_ACCESS_DENIED: errno = EACCES; break;
    case ERROR_DIR_NOT_EMPTY: errno = ENOTEMPTY; break;
    default: errno = EIO; break;
    }
    return -1;
}

static int valid_name(const char *name)
{
    if (!name || !*name || !strcmp(name, ".") || !strcmp(name, "..") ||
        strpbrk(name, "/\\:*?\"<>|")) {
        errno = EINVAL;
        return -1;
    }
    return 0;
}

int folio_fs_canonical_target(const char *target, char *out, size_t cap)
{
    char full[MAX_PATH * 4];
    if (!target || !*target || !_fullpath(full, target, sizeof full)) {
        errno = EINVAL;
        return -1;
    }
    for (char *p = full; *p; p++)
        if (*p == '\\')
            *p = '/';
    size_t n = strlen(full);
    while (n > 3 && full[n - 1] == '/')
        full[--n] = 0;
    if (GetFileAttributesA(full) == INVALID_FILE_ATTRIBUTES)
        return set_errno_from_win();
    if (n >= cap) {
        errno = ENAMETOOLONG;
        return -1;
    }
    memcpy(out, full, n + 1);
    return 0;
}

bool folio_fs_path_is_within(const char *path, const char *dir)
{
    size_t n = strlen(dir);
    if (n && (dir[n - 1] == '/' || dir[n - 1] == '\\'))
        n--;
    return _strnicmp(path, dir, n) == 0 &&
           (path[n] == 0 || path[n] == '/' || path[n] == '\\');
}

static int join(const char *dir, const char *name, char *out, size_t cap)
{
    size_t n = strlen(dir);
    int w = snprintf(out, cap, "%s%s%s", dir, n && dir[n - 1] == '/' ? "" : "/", name);
    if (w < 0 || (size_t)w >= cap) {
        errno = ENAMETOOLONG;
        return -1;
    }
    return 0;
}

int folio_fs_execute(FolioFsAction action, const char *target, const char *name,
                     char *destination, size_t destination_cap)
{
    char source[MAX_PATH * 4], parent[MAX_PATH * 4], dest[MAX_PATH * 4];
    if (folio_fs_canonical_target(target, source, sizeof source) != 0)
        return -1;
    DWORD attr = GetFileAttributesA(source);
    bool folder = (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (attr & FILE_ATTRIBUTE_REPARSE_POINT) {
        errno = ELOOP;
        return -1;
    }
    if (action == FOLIO_FS_DELETE) {
        BOOL ok = folder ? RemoveDirectoryA(source) : DeleteFileA(source);
        return ok ? 0 : set_errno_from_win();
    }
    if (valid_name(name) != 0)
        return -1;
    snprintf(parent, sizeof parent, "%s", source);
    char *slash = strrchr(parent, '/');
    if ((action == FOLIO_FS_CREATE_FILE || action == FOLIO_FS_CREATE_FOLDER) && folder) {
        if (join(source, name, dest, sizeof dest) != 0)
            return -1;
    } else {
        if (!slash)
            return errno = EINVAL, -1;
        if (slash == parent + 2 && parent[1] == ':')
            slash[1] = 0;
        else
            *slash = 0;
        if (join(parent, name, dest, sizeof dest) != 0)
            return -1;
    }
    if (destination && strlen(dest) >= destination_cap)
        return errno = ENAMETOOLONG, -1;
    BOOL ok = FALSE;
    switch (action) {
    case FOLIO_FS_CREATE_FILE: {
        HANDLE h = CreateFileA(dest, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            CloseHandle(h);
            ok = TRUE;
        }
        break;
    }
    case FOLIO_FS_CREATE_FOLDER: ok = CreateDirectoryA(dest, NULL); break;
    case FOLIO_FS_RENAME: ok = MoveFileExA(source, dest, 0); break;
    case FOLIO_FS_DUPLICATE:
        if (folder)
            return errno = EISDIR, -1;
        ok = CopyFileA(source, dest, TRUE);
        break;
    default: errno = EINVAL; return -1;
    }
    if (!ok)
        return set_errno_from_win();
    if (destination)
        memcpy(destination, dest, strlen(dest) + 1);
    return 0;
}
