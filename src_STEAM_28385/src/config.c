/*
  overtime.ini next to Darkest.exe. Values are read when they are used (not cached), so most changes
  apply without restarting the game. A missing file or key means the built-in default.
*/
#include "overtime.h"

static const char *ini_path(void)
{
    static char path[MAX_PATH];
    static int ready;
    if (!ready) {
        DWORD n = GetModuleFileNameA(NULL, path, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) n = 0;
        while (n > 0 && path[n - 1] != '\\') n--;
        const char *name = OVERTIME_INI_FILE;
        for (int i = 0; name[i] && n < MAX_PATH - 1; i++) path[n++] = name[i];
        path[n] = 0;
        ready = 1;
    }
    return path;
}

int config_int(const char *section, const char *key, int fallback)
{
    return (int)GetPrivateProfileIntA(section, key, fallback, ini_path());
}

void config_string(const char *section, const char *key, const char *fallback, char *out, DWORD size)
{
    GetPrivateProfileStringA(section, key, fallback, out, size, ini_path());
}

const char *parse_float(const char *s, float *out, int *ok)
{
    while (*s == ' ' || *s == '\t' || *s == ',') s++;
    int negative = 0, digits = 0;
    float v = 0, scale = 0.1f;
    if (*s == '-') { negative = 1; s++; } else if (*s == '+') s++;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (float)(*s - '0'); s++; digits++; }
    if (*s == '.') {
        s++;
        while (*s >= '0' && *s <= '9') { v += scale * (float)(*s - '0'); scale *= 0.1f; s++; digits++; }
    }
    *ok = digits > 0;
    if (*ok) *out = negative ? -v : v;
    return s;
}

const char *next_word(const char *s, char *out, int size)
{
    int n = 0;
    while (*s == ' ' || *s == '\t' || *s == ',') s++;
    while (*s && *s != ' ' && *s != '\t' && *s != ',') { if (n < size - 1) out[n++] = *s; s++; }
    out[n] = 0;
    return s;
}
