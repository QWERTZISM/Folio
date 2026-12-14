/* Windows implementations of the POSIX helpers declared in
 * compat/win/folio_win.h: paths, environment, pipes and child processes.
 * Children run in a kill-on-close job object so stopping a task also stops
 * everything it started, like killing a process group on POSIX. */
#ifdef _WIN32
#include <windows.h>
#include <stdarg.h>
#include <stdbool.h>
#ifndef PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE
#define PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE 0x00020016
#endif
#include <sys/wait.h>

#include <psapi.h>

double folio_rss_mib(void)
{
    PROCESS_MEMORY_COUNTERS pmc;
    return K32GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc)
               ? (double)pmc.WorkingSetSize / (1024.0 * 1024.0) : -1;
}

int folio_exe_path(char *out, size_t cap)
{
    DWORD n = GetModuleFileNameA(NULL, out, (DWORD)cap);
    if (!n || n >= cap)
        return -1;
    for (DWORD i = 0; i < n; i++)
        if (out[i] == '\\')
            out[i] = '/';
    return (int)n;
}

typedef struct { int pid; HANDLE process, job; } WinChild;
static WinChild children[64];
static CRITICAL_SECTION child_lock;
static INIT_ONCE child_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK init_lock(PINIT_ONCE o, PVOID p, PVOID *c)
{
    (void)o; (void)p; (void)c;
    InitializeCriticalSection(&child_lock);
    return TRUE;
}
static WinChild *child_find(int pid)
{
    for (size_t i = 0; i < sizeof children / sizeof children[0]; i++)
        if (children[i].pid == pid)
            return &children[i];
    return NULL;
}

char *folio_realpath(const char *path, char *resolved)
{
    char buf[PATH_MAX];
    if (!path || !_fullpath(buf, path, sizeof buf)) {
        errno = EINVAL;
        return NULL;
    }
    if (GetFileAttributesA(buf) == INVALID_FILE_ATTRIBUTES) {
        errno = ENOENT;
        return NULL;
    }
    for (char *p = buf; *p; p++)
        if (*p == '\\')
            *p = '/';
    if (resolved) {
        strcpy(resolved, buf);
        return resolved;
    }
    return _strdup(buf);
}

ssize_t folio_getline(char **line, size_t *cap, FILE *f)
{
    size_t n = 0;
    int c;
    if (!*line || !*cap) {
        *cap = 128;
        if (!(*line = malloc(*cap)))
            return -1;
    }
    while ((c = fgetc(f)) != EOF) {
        if (n + 2 > *cap) {
            char *grown = realloc(*line, *cap * 2);
            if (!grown)
                return -1;
            *line = grown;
            *cap *= 2;
        }
        (*line)[n++] = (char)c;
        if (c == '\n')
            break;
    }
    if (!n)
        return -1;
    (*line)[n] = 0;
    return (ssize_t)n;
}

int folio_fcntl(int fd, int cmd, ...)
{
    (void)fd;
    return cmd == F_GETFL || cmd == F_GETFD ? 0 : 0;
}
ssize_t folio_readlink(const char *path, char *buf, size_t cap)
{
    (void)path; (void)buf; (void)cap;
    errno = EINVAL;
    return -1;
}
int folio_symlink(const char *target, const char *path)
{
    (void)target; (void)path;
    errno = ENOSYS;
    return -1;
}
int folio_setenv(const char *name, const char *value, int overwrite)
{
    if (!overwrite && getenv(name))
        return 0;
    return _putenv_s(name, value) ? -1 : 0;
}
int folio_unsetenv(const char *name) { return _putenv_s(name, "") ? -1 : 0; }
char *folio_strndup(const char *s, size_t n)
{
    size_t len = strnlen(s, n);
    char *r = malloc(len + 1);
    if (r) {
        memcpy(r, s, len);
        r[len] = 0;
    }
    return r;
}
char *folio_mkdtemp(char *templ)
{
    size_t n = strlen(templ);
    if (n < 6 || strcmp(templ + n - 6, "XXXXXX"))
        return errno = EINVAL, NULL;
    for (int attempt = 0; attempt < 100; attempt++) {
        unsigned v = (unsigned)GetTickCount() ^ ((unsigned)GetCurrentProcessId() << 8) ^ (unsigned)(attempt * 7919);
        for (int i = 0; i < 6; i++, v /= 36)
            templ[n - 6 + i] = "abcdefghijklmnopqrstuvwxyz0123456789"[v % 36];
        if (_mkdir(templ) == 0)
            return templ;
        if (errno != EEXIST)
            return NULL;
    }
    return NULL;
}
int folio_pipe(int fds[2]) { return _pipe(fds, 65536, _O_BINARY | _O_NOINHERIT); }

ssize_t folio_read_nb(int fd, void *buf, size_t n)
{
    HANDLE h = (HANDLE)_get_osfhandle(fd);
    DWORD avail = 0;
    if (h == INVALID_HANDLE_VALUE)
        return errno = EBADF, -1;
    if (!PeekNamedPipe(h, NULL, 0, NULL, &avail, NULL))
        return GetLastError() == ERROR_BROKEN_PIPE ? 0 : (errno = EIO, -1);
    if (!avail)
        return errno = EAGAIN, -1;
    if (avail < n)
        n = avail;
    return _read(fd, buf, (unsigned)n);
}

/* Quote one argument per the MSVC runtime rules used by CreateProcess. */
static void append_arg(char *cmd, size_t cap, size_t *len, const char *arg)
{
    bool quote = !*arg || strpbrk(arg, " \t\"") != NULL;
    if (*len && *len + 1 < cap)
        cmd[(*len)++] = ' ';
    if (quote && *len + 1 < cap)
        cmd[(*len)++] = '"';
    for (const char *p = arg; *p && *len + 3 < cap; p++) {
        size_t slashes = 0;
        while (*p == '\\') {
            slashes++;
            p++;
        }
        if (!*p) {
            for (size_t i = 0; i < (quote ? slashes * 2 : slashes) && *len + 1 < cap; i++)
                cmd[(*len)++] = '\\';
            break;
        }
        if (*p == '"')
            slashes = slashes * 2 + 1;
        for (size_t i = 0; i < slashes && *len + 1 < cap; i++)
            cmd[(*len)++] = '\\';
        cmd[(*len)++] = *p;
    }
    if (quote && *len + 1 < cap)
        cmd[(*len)++] = '"';
    cmd[*len] = 0;
}

static bool on_path(const char *exe)
{
    char found[MAX_PATH];
    return SearchPathA(NULL, exe, ".exe", sizeof found, found, NULL) > 0;
}

int folio_spawn_ex(const char *cwd, char *const argv[], int *child_in,
                   int *child_out, int merge_stderr, void *console)
{
    static char cmd[32768];
    size_t len = 0;
    int in[2] = {-1, -1}, out[2] = {-1, -1};
    InitOnceExecuteOnce(&child_once, init_lock, NULL, NULL);
    cmd[0] = 0;
    /* "sh -c CMD" from the task runner: use sh when installed (Git for
     * Windows, MSYS2), otherwise cmd.exe. */
    if (!strcmp(argv[0], "sh") && argv[1] && !strcmp(argv[1], "-c") && argv[2] && !on_path("sh")) {
        snprintf(cmd, sizeof cmd, "cmd.exe /d /s /c \"%s\"", argv[2]);
        len = strlen(cmd);
    } else {
        for (int i = 0; argv[i]; i++)
            append_arg(cmd, sizeof cmd, &len, argv[i]);
    }
    STARTUPINFOEXA si;
    memset(&si, 0, sizeof si);
    si.StartupInfo.cb = sizeof si;
    LPPROC_THREAD_ATTRIBUTE_LIST attrs = NULL;
    DWORD flags = CREATE_NO_WINDOW | CREATE_SUSPENDED;
    if (console) {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(NULL, 1, 0, &size);
        attrs = malloc(size);
        if (!attrs || !InitializeProcThreadAttributeList(attrs, 1, 0, &size) ||
            !UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE,
                                       console, sizeof(void *), NULL, NULL)) {
            free(attrs);
            return errno = EIO, -1;
        }
        si.lpAttributeList = attrs;
        flags = EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED;
    } else {
        HANDLE nul = CreateFileA("NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 NULL, OPEN_EXISTING, 0, NULL);
        if ((child_in && folio_pipe(in)) || (child_out && folio_pipe(out))) {
            if (in[0] >= 0) { _close(in[0]); _close(in[1]); }
            CloseHandle(nul);
            return -1;
        }
        HANDLE hin = child_in ? (HANDLE)_get_osfhandle(in[0]) : nul;
        HANDLE hout = child_out ? (HANDLE)_get_osfhandle(out[1]) : nul;
        SetHandleInformation(hin, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
        SetHandleInformation(hout, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
        SetHandleInformation(nul, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
        si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput = hin;
        si.StartupInfo.hStdOutput = hout;
        si.StartupInfo.hStdError = merge_stderr ? hout : nul;
        PROCESS_INFORMATION pi;
        BOOL ok = CreateProcessA(NULL, cmd, NULL, NULL, TRUE, flags, NULL,
                                 cwd && *cwd ? cwd : NULL, &si.StartupInfo, &pi);
        CloseHandle(nul);
        if (child_in) _close(in[0]);
        if (child_out) _close(out[1]);
        if (!ok) {
            if (child_in) _close(in[1]);
            if (child_out) _close(out[0]);
            return errno = ENOENT, -1;
        }
        if (child_in) *child_in = in[1];
        if (child_out) *child_out = out[0];
        goto started_pi;
    started_pi:;
        HANDLE job = CreateJobObjectA(NULL, NULL);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info;
        memset(&info, 0, sizeof info);
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (job) {
            SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof info);
            AssignProcessToJobObject(job, pi.hProcess);
        }
        ResumeThread(pi.hThread);
        CloseHandle(pi.hThread);
        EnterCriticalSection(&child_lock);
        WinChild *slot = child_find(0);
        if (slot) { slot->pid = (int)pi.dwProcessId; slot->process = pi.hProcess; slot->job = job; }
        LeaveCriticalSection(&child_lock);
        if (!slot) { CloseHandle(pi.hProcess); if (job) CloseHandle(job); }
        return (int)pi.dwProcessId;
    }
    PROCESS_INFORMATION pi;
    BOOL ok = CreateProcessA(NULL, cmd, NULL, NULL, FALSE, flags, NULL,
                             cwd && *cwd ? cwd : NULL, &si.StartupInfo, &pi);
    DeleteProcThreadAttributeList(attrs);
    free(attrs);
    if (!ok)
        return errno = ENOENT, -1;
    HANDLE job = CreateJobObjectA(NULL, NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info;
    memset(&info, 0, sizeof info);
    info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (job) {
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof info);
        AssignProcessToJobObject(job, pi.hProcess);
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    EnterCriticalSection(&child_lock);
    WinChild *slot = child_find(0);
    if (slot) { slot->pid = (int)pi.dwProcessId; slot->process = pi.hProcess; slot->job = job; }
    LeaveCriticalSection(&child_lock);
    if (!slot) { CloseHandle(pi.hProcess); if (job) CloseHandle(job); }
    return (int)pi.dwProcessId;
}

int folio_spawn(const char *cwd, char *const argv[], int *child_in,
                int *child_out, int merge_stderr)
{
    return folio_spawn_ex(cwd, argv, child_in, child_out, merge_stderr, NULL);
}

int folio_kill(int pid, int sig)
{
    (void)sig;
    int target = pid < 0 ? -pid : pid;
    EnterCriticalSection(&child_lock);
    WinChild *c = child_find(target);
    BOOL ok = c && (c->job ? TerminateJobObject(c->job, 137) : TerminateProcess(c->process, 137));
    LeaveCriticalSection(&child_lock);
    return ok ? 0 : (errno = ESRCH, -1);
}

int folio_waitpid(int pid, int *status, int options)
{
    InitOnceExecuteOnce(&child_once, init_lock, NULL, NULL);
    EnterCriticalSection(&child_lock);
    WinChild *c = child_find(pid);
    HANDLE process = c ? c->process : NULL;
    LeaveCriticalSection(&child_lock);
    if (!process)
        return errno = ECHILD, -1;
    if (WaitForSingleObject(process, (options & WNOHANG) ? 0 : INFINITE) != WAIT_OBJECT_0)
        return 0;
    DWORD code = 0;
    GetExitCodeProcess(process, &code);
    if (status)
        *status = (int)code;
    EnterCriticalSection(&child_lock);
    c = child_find(pid);
    if (c) {
        CloseHandle(c->process);
        if (c->job) CloseHandle(c->job);
        memset(c, 0, sizeof *c);
    }
    LeaveCriticalSection(&child_lock);
    return pid;
}
#endif
