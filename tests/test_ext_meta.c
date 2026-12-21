#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../ext_meta.h"

int main(void)
{
    /* 4x2 opaque red, scaled into an 8x8 square: centred, transparent bands */
    unsigned char src[4 * 2 * 4], dst[8 * 8 * 4];
    for (int i = 0; i < 8; i++) {
        src[i * 4] = 255; src[i * 4 + 1] = 0; src[i * 4 + 2] = 0; src[i * 4 + 3] = 255;
    }
    assert(!ext_icon_scale(src, 4, 2, dst, 8));
    assert(dst[(0 * 8 + 0) * 4 + 3] == 0);           /* top band transparent */
    assert(dst[(4 * 8 + 4) * 4 + 0] == 255 && dst[(4 * 8 + 4) * 4 + 3] == 255);
    /* a transparent black pixel next to an opaque white one keeps it white */
    unsigned char mix[2 * 1 * 4] = {0, 0, 0, 0, 255, 255, 255, 255}, one[4];
    assert(!ext_icon_scale(mix, 2, 1, one, 1));
    assert(one[0] == 255 && one[3] == 127);
    /* big down to small */
    static unsigned char big[512 * 512 * 4];
    memset(big, 200, sizeof big);
    unsigned char small[42 * 42 * 4];
    assert(!ext_icon_scale(big, 512, 512, small, 42));
    assert(small[0] == 200 && small[42 * 42 * 4 - 1] == 200);
    assert(ext_icon_scale(NULL, 1, 1, small, 1) < 0);

    char b[16];
    ext_format_count(0, b, sizeof b); assert(!strcmp(b, ""));
    ext_format_count(534, b, sizeof b); assert(!strcmp(b, "534"));
    ext_format_count(53412, b, sizeof b); assert(!strcmp(b, "53K"));
    ext_format_count(1234567, b, sizeof b); assert(!strcmp(b, "1.2M"));

    char readme[] = "<p align=\"center\">\n  <img src=\"x.png\" width=\"80\">\n</p>\n\n\n"
                    "# Gruvbox <!-- hidden -->\n\n![shot](https://x/y.png)\nA <b>warm</b> theme.<br>Second\n\n\n\n"
                    "```html\n<div>\n\n</div>\n```\n";
    ext_readme_clean(readme);
    assert(!strstr(readme, "<img") && !strstr(readme, "<b>") && !strstr(readme, "hidden"));
    assert(!strstr(readme, "!["));
    assert(strstr(readme, "# Gruvbox"));
    assert(strstr(readme, "A warm theme.\nSecond"));
    assert(!strstr(readme, "\n\n\n\n") && strstr(readme, "<div>\n\n</div>")); /* code kept */
    assert(!strstr(readme, "Second\n\n\n"));
    assert(readme[0] != '\n');

    char url[128];
    assert(!ext_open_vsx_url("jdinhlife.gruvbox", url, sizeof url));
    assert(!strcmp(url, "https://open-vsx.org/extension/jdinhlife/gruvbox"));
    assert(ext_open_vsx_url("bad", url, sizeof url) < 0);
    assert(ext_open_vsx_url("a.b/../c", url, sizeof url) < 0);
    /* ext_release_zero: zeroes the whole range, keeps its neighbours. */
    static unsigned char block[3 * 65536 + 100];
    memset(block, 0x5a, sizeof block);
    ext_release_zero(block + 7, sizeof block - 14);
    for (size_t i = 0; i < sizeof block; i++)
        assert(block[i] == ((i < 7 || i >= sizeof block - 7) ? 0x5a : 0));
    memset(block, 0x33, 64);
    ext_release_zero(block + 1, 10); /* smaller than a page: plain memset */
    assert(block[0] == 0x33 && block[1] == 0 && block[10] == 0 && block[11] == 0x33);
    ext_release_zero(NULL, 10);
    puts("ext_meta ok");
    return 0;
}
