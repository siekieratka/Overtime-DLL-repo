/* overtime.log next to Darkest.exe: written fresh at every game start, one line per event. */
#include "overtime.h"

static void exe_folder_file(const WCHAR *name, WCHAR *path)
{
    DWORD n = GetModuleFileNameW(NULL, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) { path[0] = 0; return; }
    while (n > 0 && path[n - 1] != L'\\') n--;
    for (int i = 0; name[i] && n < MAX_PATH - 1; i++) path[n++] = name[i];
    path[n] = 0;
}

static void log_write(const char *text, DWORD len, int fresh)
{
    WCHAR path[MAX_PATH];
    exe_folder_file(L"" OVERTIME_LOG_FILE, path);
    if (!path[0]) return;
    HANDLE h = CreateFileW(path, fresh ? GENERIC_WRITE : FILE_APPEND_DATA, FILE_SHARE_READ, NULL,
                           fresh ? CREATE_ALWAYS : OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD written;
    WriteFile(h, text, len, &written, NULL);
    CloseHandle(h);
}

typedef struct { char *buf; int len, cap; } Out;

static void out_char(Out *o, char c) { if (o->len < o->cap - 1) o->buf[o->len++] = c; }
static void out_str(Out *o, const char *s) { if (!s) s = "(null)"; while (*s) out_char(o, *s++); }

static void out_uint(Out *o, unsigned long long v, unsigned base)
{
    char t[24]; int n = 0;
    do { unsigned d = (unsigned)(v % base); t[n++] = (char)(d < 10 ? '0' + d : 'A' + d - 10); v /= base; } while (v && n < 23);
    while (n) out_char(o, t[--n]);
}

int log_format(char *buf, int cap, const char *fmt, va_list ap)
{
    Out o = { buf, 0, cap };
    for (; *fmt; fmt++) {
        if (*fmt != '%') { out_char(&o, *fmt); continue; }
        switch (*++fmt) {
        case 's': out_str(&o, va_arg(ap, const char *)); break;
        case 'd': { int v = va_arg(ap, int); if (v < 0) { out_char(&o, '-'); out_uint(&o, (unsigned)(-(v + 1)) + 1u, 10); } else out_uint(&o, (unsigned)v, 10); break; }
        case 'u': out_uint(&o, va_arg(ap, unsigned), 10); break;
        case 'x': out_uint(&o, va_arg(ap, unsigned), 16); break;
        case 'p': out_str(&o, "0x"); out_uint(&o, (ULONG_PTR)va_arg(ap, void *), 16); break;
        case '%': out_char(&o, '%'); break;
        case 0: fmt--; break;
        default: out_char(&o, '%'); out_char(&o, *fmt); break;
        }
    }
    buf[o.len] = 0;
    return o.len;
}

void log_reset(const char *first_line)
{
    char line[256];
    int n = 0;
    while (first_line[n] && n < 250) { line[n] = first_line[n]; n++; }
    line[n++] = '\r'; line[n++] = '\n';
    log_write(line, (DWORD)n, 1);
}

/* Appends one line (CRLF added). */
void log_printf(const char *fmt, ...)
{
    char line[700];
    va_list ap;
    va_start(ap, fmt);
    int n = log_format(line, (int)sizeof(line) - 2, fmt, ap);
    va_end(ap);
    line[n++] = '\r'; line[n++] = '\n';
    log_write(line, (DWORD)n, 0);
}
