#pragma once
#include <stdio.h>
#include <string.h>
static inline int slot_in_use(const char *saves, int n)
{
    char pat[32]; snprintf(pat, sizeof pat, "sdimg_SAVEDATASARC%04d", n);
    return strstr(saves, pat) != NULL;
}
