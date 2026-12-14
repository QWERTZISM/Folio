#ifndef FOLIO_WIN_SYS_WAIT_H
#define FOLIO_WIN_SYS_WAIT_H
#include <sys/types.h>
#define WNOHANG 1
#define WIFEXITED(s) 1
#define WEXITSTATUS(s) (s)
#define WIFSIGNALED(s) 0
#define WTERMSIG(s) 0
int folio_waitpid(int pid, int *status, int options);
#define waitpid folio_waitpid
#endif
