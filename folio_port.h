/* Small portability helpers shared by Linux, macOS and Windows builds. */
#ifndef FOLIO_PORT_H
#define FOLIO_PORT_H
#include <sys/stat.h>
#ifndef FOLIO_MTIME_SEC
#if defined(__APPLE__)
#define FOLIO_MTIME_SEC(s) ((long long)(s).st_mtimespec.tv_sec)
#define FOLIO_MTIME_NSEC(s) ((long)(s).st_mtimespec.tv_nsec)
#define FOLIO_SET_MTIME(s, sec, nsec) ((s).st_mtimespec.tv_sec = (time_t)(sec), (s).st_mtimespec.tv_nsec = (long)(nsec))
#else
#define FOLIO_MTIME_SEC(s) ((long long)(s).st_mtim.tv_sec)
#define FOLIO_MTIME_NSEC(s) ((long)(s).st_mtim.tv_nsec)
#define FOLIO_SET_MTIME(s, sec, nsec) ((s).st_mtim.tv_sec = (time_t)(sec), (s).st_mtim.tv_nsec = (long)(nsec))
#endif
#endif
#endif
