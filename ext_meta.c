#include "ext_meta.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#ifdef __linux__
#include <stdint.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

int ext_icon_scale(const unsigned char *src, int sw, int sh, unsigned char *dst, int size)
{
    if (!src || !dst || sw <= 0 || sh <= 0 || size <= 0)
        return -1;
    memset(dst, 0, (size_t)size * (size_t)size * 4);
    /* scale so the longer side is `size`; the shorter one is centred */
    int tw = sw >= sh ? size : (int)((long long)size * sw / sh);
    int th = sh >= sw ? size : (int)((long long)size * sh / sw);
    if (tw < 1) tw = 1;
    if (th < 1) th = 1;
    int ox = (size - tw) / 2, oy = (size - th) / 2;
    for (int y = 0; y < th; y++) {
        int y0 = (int)((long long)y * sh / th), y1 = (int)((long long)(y + 1) * sh / th);
        if (y1 <= y0) y1 = y0 + 1;
        for (int x = 0; x < tw; x++) {
            int x0 = (int)((long long)x * sw / tw), x1 = (int)((long long)(x + 1) * sw / tw);
            if (x1 <= x0) x1 = x0 + 1;
            unsigned long long r = 0, g = 0, b = 0, a = 0, n = 0;
            for (int sy = y0; sy < y1 && sy < sh; sy++) {
                const unsigned char *p = src + ((size_t)sy * (size_t)sw + (size_t)x0) * 4;
                for (int sx = x0; sx < x1 && sx < sw; sx++, p += 4) {
                    /* weight colour by alpha so transparent pixels do not darken edges */
                    r += (unsigned long long)p[0] * p[3];
                    g += (unsigned long long)p[1] * p[3];
                    b += (unsigned long long)p[2] * p[3];
                    a += p[3];
                    n++;
                }
            }
            unsigned char *q = dst + ((size_t)(y + oy) * (size_t)size + (size_t)(x + ox)) * 4;
            if (a) {
                q[0] = (unsigned char)(r / a);
                q[1] = (unsigned char)(g / a);
                q[2] = (unsigned char)(b / a);
            }
            q[3] = (unsigned char)(n ? a / n : 0);
        }
    }
    return 0;
}

void ext_format_count(long n, char *out, size_t cap)
{
    if (!out || !cap)
        return;
    if (n <= 0)
        out[0] = 0;
    else if (n >= 1000000)
        snprintf(out, cap, "%.1fM", (double)n / 1e6);
    else if (n >= 1000)
        snprintf(out, cap, "%ldK", n / 1000);
    else
        snprintf(out, cap, "%ld", n);
}

size_t ext_readme_clean(char *text)
{
    if (!text)
        return 0;
    char *w = text;
    const char *r = text;
    int in_code = 0;
    while (*r) {
        if (r == text || r[-1] == '\n') {
            const char *s = r;
            while (*s == ' ')
                s++;
            if (!strncmp(s, "```", 3))
                in_code = !in_code;
        }
        if (in_code) {
            *w++ = *r++;
            continue;
        }
        if (!strncmp(r, "<!--", 4)) {
            const char *end = strstr(r + 4, "-->");
            r = end ? end + 3 : r + strlen(r);
            continue;
        }
        if (*r == '<' && (isalpha((unsigned char)r[1]) || r[1] == '/')) {
            const char *end = strchr(r, '>');
            const char *nl = strchr(r, '\n');
            if (end && (!nl || end < nl || (end - r) < 400)) {
                /* a <br> or a closing block tag ends a line */
                if (!strncmp(r, "<br", 3) || !strncmp(r, "</p", 3) || !strncmp(r, "</div", 5) ||
                    !strncmp(r, "</h", 3))
                    *w++ = '\n';
                r = end + 1;
                continue;
            }
        }
        if (r[0] == '!' && r[1] == '[') {
            /* ![alt](url) or ![alt][ref]: images are not shown */
            const char *close = strchr(r + 2, ']');
            if (close && (close[1] == '(' || close[1] == '[')) {
                const char *end = strchr(close + 2, close[1] == '(' ? ')' : ']');
                if (end) {
                    r = end + 1;
                    continue;
                }
            }
        }
        *w++ = *r++;
    }
    *w = 0;
    /* collapse runs of blank (or whitespace only) lines to one blank line;
     * leave fenced code alone */
    char *out = text;
    const char *p = text;
    int blank_run = 0;
    int fenced = 0;
    while (*p) {
        const char *eol = strchr(p, '\n');
        size_t len = eol ? (size_t)(eol - p) : strlen(p);
        const char *q = p;
        while (q < p + len && (*q == ' ' || *q == '\t' || *q == '\r'))
            q++;
        int blank = q == p + len;
        if (!strncmp(q, "```", 3))
            fenced = !fenced;
        if (blank && !fenced) {
            if (blank_run++ == 0 && out != text)
                *out++ = '\n';
        } else {
            blank_run = 0;
            memmove(out, p, len);
            out += len;
            *out++ = '\n';
        }
        if (!eol)
            break;
        p = eol + 1;
    }
    while (out > text && out[-1] == '\n' && (out - 1 == text || out[-2] == '\n'))
        out--;
    *out = 0;
    return (size_t)(out - text);
}

int ext_open_vsx_url(const char *id, char *out, size_t cap)
{
    if (!id || !out)
        return -1;
    const char *dot = strchr(id, '.');
    if (!dot || dot == id || !dot[1])
        return -1;
    for (const char *p = id; *p; p++)
        if (!isalnum((unsigned char)*p) && !strchr("._-", *p))
            return -1;
    int w = snprintf(out, cap, "https://open-vsx.org/extension/%.*s/%s", (int)(dot - id), id, dot + 1);
    return w < 0 || (size_t)w >= cap ? -1 : 0;
}

void ext_release_zero(void *p, size_t n)
{
    if (!p || !n)
        return;
#if defined(__linux__) && defined(MADV_DONTNEED)
    long ps = sysconf(_SC_PAGESIZE);
    if (ps > 0 && n >= 2 * (size_t)ps) {
        uintptr_t b = (uintptr_t)p, e = b + n, mask = (uintptr_t)ps - 1;
        uintptr_t pb = (b + mask) & ~mask, pe = e & ~mask;
        if (pe > pb && madvise((void *)pb, pe - pb, MADV_DONTNEED) == 0) {
            memset(p, 0, pb - b);
            memset((void *)pe, 0, e - pe);
            return;
        }
    }
#endif
    memset(p, 0, n);
}
