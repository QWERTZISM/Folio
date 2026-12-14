/* Windows (MinGW-w64) portability layer, force-included on WIN32 builds.
 * Maps the small POSIX subset Folio uses onto the C runtime and Win32.
 * Process, pipe and pseudo-terminal support lives in win_proc.c. */
#ifndef FOLIO_WIN_H
#define FOLIO_WIN_H
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <io.h>
#include <direct.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <time.h>
#include <limits.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif
#ifndef O_NONBLOCK
#define O_NONBLOCK 0
#endif
#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif
#ifndef O_CLOEXEC
#define O_CLOEXEC _O_NOINHERIT
#endif
#ifndef O_DIRECTORY
#define O_DIRECTORY 0
#endif
#ifndef S_ISLNK
#define S_ISLNK(m) 0
#endif
#ifndef S_IFLNK
#define S_IFLNK 0
#endif
#ifndef S_ISSOCK
#define S_ISSOCK(m) 0
#endif
#ifndef F_GETFL
#define F_GETFL 3
#define F_SETFL 4
#define F_GETFD 1
#define F_SETFD 2
#define FD_CLOEXEC 1
#endif
#ifndef SIGKILL
#define SIGKILL 9
#endif
#ifndef SIGPIPE
#define SIGPIPE 13
#endif
#ifndef SIGHUP
#define SIGHUP 1
#endif
#ifndef SIGCHLD
#define SIGCHLD 17
#endif

#define FOLIO_MTIME_SEC(s) ((long long)(s).st_mtime)
#define FOLIO_MTIME_NSEC(s) 0L
#define FOLIO_SET_MTIME(s, sec, nsec) ((s).st_mtime = (time_t)(sec), (void)(nsec))

#define lstat(p, s) stat((p), (s))
#define mkdir(p, m) _mkdir(p)
#define fsync(fd) _commit(fd)
#define chown(p, u, g) 0
#define fchmod(fd, m) 0
#define getuid() 0
/* No fork on Windows: call sites spawn through folio_spawn under _WIN32;
 * these keep the unreachable POSIX branches compiling. */
#define fork() (errno = ENOSYS, -1)
#define setpgid(a, b) 0
#define geteuid() 0

#ifdef __cplusplus
extern "C" {
#endif
char *folio_realpath(const char *path, char *resolved);
#define realpath folio_realpath
ssize_t folio_getline(char **line, size_t *cap, FILE *f);
#define getline folio_getline
int folio_fcntl(int fd, int cmd, ...);
#define fcntl folio_fcntl
ssize_t folio_readlink(const char *path, char *buf, size_t cap);
#define readlink folio_readlink
int folio_symlink(const char *target, const char *path);
#define symlink folio_symlink
int folio_setenv(const char *name, const char *value, int overwrite);
#define setenv folio_setenv
int folio_unsetenv(const char *name);
#define unsetenv folio_unsetenv
int folio_kill(int pid, int sig);
#define kill folio_kill
int folio_pipe(int fds[2]);
#define pipe folio_pipe
char *folio_mkdtemp(char *templ);
#define mkdtemp folio_mkdtemp
char *folio_strndup(const char *s, size_t n);
#define strndup folio_strndup
/* Resident memory (working set) of this process in MiB, -1 on error. */
double folio_rss_mib(void);
/* Full path of folio.exe with forward slashes; returns its length or -1. */
int folio_exe_path(char *out, size_t cap);
/* Read without blocking from a pipe: -1/EAGAIN when no data is waiting. */
ssize_t folio_read_nb(int fd, void *buf, size_t n);
/* Spawn argv in cwd with pipes. child_in/child_out may be NULL. When
 * merge_stderr is false, stderr goes to NUL. Returns the process id. */
int folio_spawn(const char *cwd, char *const argv[], int *child_in,
                int *child_out, int merge_stderr);
/* Same, attaching the child to a pseudo console (HPCON) when non-NULL. */
int folio_spawn_ex(const char *cwd, char *const argv[], int *child_in,
                   int *child_out, int merge_stderr, void *console);
#ifdef __cplusplus
}
#endif
#endif
#endif
