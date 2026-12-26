#define _POSIX_C_SOURCE 200112L
#include "home.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <termios.h>
#include <signal.h>
#include <errno.h>
#include <ctype.h>
static struct termios saved;
static int active, mouse_active;
static volatile sig_atomic_t stopping;
static Cell *old;
static int oldcols, oldrows;
enum {
    CHAR_AUTO, CHAR_UTF8, CHAR_VT100, CHAR_ASCII
};
static int charset = CHAR_AUTO, graphics, linux_console;

/* Keep the Unix home-directory convention out of the portable UI. */
const char *platform_config_path(void)
{
    static char path[1024];
    const char *home = getenv("HOME");
    if (!home || !*home || strlen(home) + sizeof("/.home.cfg") > sizeof(path))
        return NULL;
    strcpy(path, home);
    strcat(path, "/.home.cfg");
    return path;
}

int term_charset(const char *s)
{
    if (!strcmp(s, "auto"))
        charset = CHAR_AUTO;
    else if (!strcmp(s, "utf8") || !strcmp(s, "utf-8"))
        charset = CHAR_UTF8;
    else if (!strcmp(s, "vt100"))
        charset = CHAR_VT100;
    else if (!strcmp(s, "ascii"))
        charset = CHAR_ASCII;
    else return 0;
    return 1;
}

/* Inspect the locale environment, not the installed locale database:
 * legacy systems may have no UTF-8 locale installed. */
static int detect_charset(void)
{
    const char *s;
    char locale[128];
    size_t i;
    s = getenv("LC_ALL");
    if (!s || !*s)
        s = getenv("LC_CTYPE");
    if (!s || !*s)
        s = getenv("LANG");
    if (!s)
        s = "";
    for (i = 0; s[i] && i < sizeof(locale) - 1; i++)
        locale[i] = (char)tolower((unsigned char)s[i]);
    locale[i] = 0;
    return strstr(locale, "utf-8") || strstr(locale, "utf8") ?
        CHAR_UTF8 : CHAR_VT100;
}

/* G0 is ASCII (B), DEC Special Graphics (0), or Linux PC mapping (U).
 * Switch only when
 * necessary, and always return to ASCII before leaving a frame. */
static void graphic_set(int on)
{
    if (graphics != on) {
        fputs(on == 2 ? "\033(U" : on ? "\033(0" : "\033(B", stdout);
        graphics = on;
    }
}

static void stop(int sig)
{
    (void) sig;
    stopping = 1;
}

int term_quit(void)
{
    return stopping != 0;
}

int term_open(void)
{
    struct termios t;
    const char *term = getenv("TERM");
    linux_console = term && (!strcmp(term, "linux") || !strncmp(term, "linux-", 6));
    if (!isatty(0) || !isatty(1) || tcgetattr(0, &saved))
        return 0;
    t = saved;
    t.c_lflag &= ~(ICANON | ECHO);
    t.c_iflag &= ~(IXON | ICRNL);
    t.c_cc[VMIN] = 0;
    t.c_cc[VTIME] = 0;
    if (tcsetattr(0, TCSAFLUSH, &t))
        return 0;
    active = 1;
    if (charset == CHAR_AUTO)
        charset = detect_charset();
    graphics = 0;
    signal(SIGINT, stop);
    signal(SIGTERM, stop);
    signal(SIGHUP, stop);
    printf("\017\033(B\033[?1049h\033[?25l\033[?7l\033[2J");
    /* Old xterm accepts 1000 and ignores newer modes if unsupported. */
    mouse_active = mouse_enabled && !linux_console && term &&
                   strcmp(term, "dumb") && strncmp(term, "vt", 2);
    if (mouse_active)
        fputs("\033[?1000h\033[?1002h\033[?1006h", stdout);
    fflush(stdout);
    return 1;
}

void term_close(void)
{
    if (active) {
        if (mouse_active) {
            fputs("\033[?1006l\033[?1002l\033[?1000l", stdout);
            mouse_active = 0;
        }
        graphic_set(0);
        /* Clear HOME before restoring the saved screen. On older terminals
         * that ignore 1049, this leaves a clean screen and cursor at home. */
        fputs("\017\033(B\033[0m\033[?7h\033[2J\033[H\033[?1049l\033[?25h", stdout);
        fflush(stdout);
        tcsetattr(0, TCSAFLUSH, &saved);
        active = 0;
    }
    free(old);
    old = NULL;
}

int term_size(void)
{
    struct winsize w;
    int c = 80, r = 25;
    Cell *p;
    if (ioctl(1, TIOCGWINSZ, &w) == 0) {
        if (w.ws_col)
            c = w.ws_col;
        if (w.ws_row)
            r = w.ws_row;
    }
    /* Keep the shared framebuffer below 64K, even on a 16-bit target. */
    if (c > 240)
        c = 240;
    if (r > 120)
        r = 120;
    if (c == cols && r == rows)
        return 0;
    p = malloc((size_t)c * r * sizeof(Cell));
    if (!p)
        return -1;
    free(screen);
    screen = p;
    cols = c;
    rows = r;
    free(old);
    old = NULL;
    printf("\033[2J");
    return 1;
}

static int byte(int ms)
{
    fd_set s;
    struct timeval t;
    unsigned char c;
    int r;
    FD_ZERO(&s);
    FD_SET(0, &s);
    t.tv_sec = ms / 1000;
    t.tv_usec = (ms % 1000) * 1000;
    r = select(1, &s, NULL, NULL, &t);
    if (r > 0 && read(0, &c, 1) == 1)
        return c;
    return -1;
}

/* Decode both SGR and the original three-byte xterm mouse payload.
 * Bound the numbers before multiplying (also safe with 16-bit int). */
static int mouse_number(const char **p, int *value)
{
    int n = 0;
    if (**p < '0' || **p > '9') return 0;
    while (**p >= '0' && **p <= '9') {
        if (n > 999) return 0;
        n = n * 10 + *(*p)++ - '0';
    }
    *value = n;
    return 1;
}

static int mouse_report(int b, int x, int y, int release)
{
    if (!mouse_active || b < 0 || b > 127 ||
            x < 1 || y < 1 || x > cols || y > rows)
        return 0;
    mouse.x = x - 1;
    mouse.y = y - 1;
    mouse.modifiers = b & 28;
    mouse.button = b & 3;
    if (release || (!(b & 64) && (b & 3) == 3))
        mouse.event = M_RELEASE;
    else if (b & 64)
        mouse.event = M_WHEEL;
    else if (b & 32)
        mouse.event = M_DRAG;
    else
        mouse.event = M_PRESS;
    return K_MOUSE;
}

static int sgr_mouse(const char *s)
{
    int b, x, y;
    if (*s++ != '<' || !mouse_number(&s, &b) || *s++ != ';' ||
            !mouse_number(&s, &x) || *s++ != ';' ||
            !mouse_number(&s, &y) ||
            (*s != 'M' && *s != 'm') || s[1])
        return 0;
    return mouse_report(b, x, y, *s == 'm');
}

int term_key(int ms)
{
    static int d, i, pending, legacy, idle, overflow;
    static char seq[32];
    int c, wait = ms;
    if (!pending) {
        c = byte(ms);
        if (c < 0) return 0;
        if (c == 127 || c == 8) return K_BACK;
        if (c != 27) return c;
        d = byte(25);
        if (d < 0) return 27;
        if (d != '[' && d != 'O') return 27;
        pending = 1;
        i = legacy = idle = overflow = 0;
        wait = 25;
    }
    /* Once CSI/SS3 starts, retain a fragmented report across polls.
     * Expire abandoned sequences after about one second of idle time. */
    for (;;) {
        c = byte(wait);
        if (c < 0) {
            idle += wait;
            if (idle >= 1000) pending = 0;
            return 0;
        }
        idle = 0;
        wait = 0;
        if (legacy) {
            seq[i++] = (char)c;
            if (i < 4) continue;
            pending = 0;
            return mouse_report((unsigned char)seq[1] - 32,
                                (unsigned char)seq[2] - 32,
                                (unsigned char)seq[3] - 32, 0);
        }
        if (d == '[' && i == 0 && c == 'M') {
            seq[i++] = 'M';
            legacy = 1;
            continue;
        }
        if (i < (int)sizeof(seq) - 1)
            seq[i++] = (char)c;
        else overflow = 1;
        /* Linux console F1-F5: ESC [ [ A through ESC [ [ E. */
        if (i == 1 && d == '[' && c == '[') continue;
        if (c >= 64 && c <= 126) break;
    }
    pending = 0;
    if (overflow) return 0;
    seq[i] = 0;
    if (d == '[' && seq[0] == '<') return sgr_mouse(seq);
    if (d == '[' && seq[0] == '[' && seq[1] >= 'A' && seq[1] <= 'E' && !seq[2])
        return K_F1 + seq[1] - 'A';
    if (!strcmp(seq, "A"))
        return K_UP;
    if (!strcmp(seq, "B"))
        return K_DOWN;
    if (!strcmp(seq, "C"))
        return K_RIGHT;
    if (!strcmp(seq, "D"))
        return K_LEFT;
    if (!strcmp(seq, "H") || !strcmp(seq, "1~"))
        return K_HOME;
    if (!strcmp(seq, "F") || !strcmp(seq, "4~"))
        return K_END;
    if (!strcmp(seq, "5~"))
        return K_PGUP;
    if (!strcmp(seq, "6~"))
        return K_PGDN;
    if (!strcmp(seq, "21~"))
        return K_F10;
    if (!strcmp(seq, "P") || !strcmp(seq, "11~"))
        return K_F1;
    if (!strcmp(seq, "Q") || !strcmp(seq, "12~"))
        return K_F2;
    if (!strcmp(seq, "R") || !strcmp(seq, "13~"))
        return K_F3;
    if (!strcmp(seq, "S") || !strcmp(seq, "14~"))
        return K_F4;
    if (!strcmp(seq, "15~"))
        return K_F5;
    if (!strcmp(seq, "17~"))
        return K_F6;
    if (!strcmp(seq, "18~"))
        return K_F7;
    if (!strcmp(seq, "19~"))
        return K_F8;
    if (!strcmp(seq, "20~"))
        return K_F9;
    return 0;
}

static void colour(unsigned a)
{
    static const int map[] = {
        0, 4, 2, 6, 1, 5, 3, 7
    };
    if ((a & 128) && linux_console) {
        /* The Linux console has bright foregrounds but not backgrounds. */
        printf("\033[0;1;%d;40m", 30 + map[(a >> 4) & 7]);
    } else if (a & 128) {
        /* aixterm bright backgrounds, also supported by xterm. */
        printf("\033[0;%d;%dm", (a & 8 ? 90 : 30) + map[a & 7],
               100 + map[(a >> 4) & 7]);
    } else if (charset == CHAR_UTF8)
        printf("\033[0;%d;%dm", (a & 8 ? 90 : 30) + map[a & 7], 40 + map[(a >> 4) & 7]);
    else
        /* Traditional SGR brightness works on pre-aixterm consoles. */
        printf("\033[0;%d;%d;%dm", a & 8 ? 1 : 22, 30 + map[a & 7], 40 + map[(a >> 4) & 7]);
}

static void glyph(unsigned char c)
{
    static const struct {
        unsigned char cp437;
        char dec, ascii;
        const char *utf8;
    } lines[] = {
        {
            7, '~', '*', "\342\200\242"
        },
        {
            218, 'l', '+', "\342\224\214"
        },
        {
            191, 'k', '+', "\342\224\220"
        },
        {
            192, 'm', '+', "\342\224\224"
        },
        {
            217, 'j', '+', "\342\224\230"
        },
        {
            179, 'x', '|', "\342\224\202"
        },
        {
            196, 'q', '-', "\342\224\200"
        },
        {
            195, 't', '+', "\342\224\234"
        },
        {
            180, 'u', '+', "\342\224\244"
        },
        {
            194, 'w', '+', "\342\224\254"
        },
        {
            193, 'v', '+', "\342\224\264"
        },
        {
            197, 'n', '+', "\342\224\274"
        }
    };
    unsigned i;
    for (i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) {
        if (lines[i].cp437 != c)
            continue;
        if (charset == CHAR_UTF8)
            fputs(lines[i].utf8, stdout);
        else if (charset == CHAR_ASCII)
            putchar(lines[i].ascii);
        else {
            graphic_set(1);
            putchar(lines[i].dec);
        }
        return;
    }
    graphic_set(0);
    putchar(c >= 32 && c < 127 ? c : '?');
}

void term_invalidate(void)
{
    free(old);
    old = NULL;
}

void term_draw(void)
{
    int y, x, i, a = -1, force = !old || oldcols != cols || oldrows != rows;
    if (force) {
        free(old);
        old = malloc((size_t)cols * rows * sizeof(Cell));
        oldcols = cols;
        oldrows = rows;
    }
    for (y = 0; y < rows; y++) {
        x = 0;
        while (x < cols) {
            i = y * cols + x;
            if (!force && old && screen[i].ch == old[i].ch && screen[i].attr == old[i].attr) {
                x++;
                continue;
            }
            printf("\033[%d;%dH", y + 1, x + 1);
            do {
                i = y * cols + x;
                if (a != screen[i].attr) {
                    a = screen[i].attr;
                    colour((unsigned)a);
                }
                if (linux_console && (a & 128) && screen[i].ch == ' ') {
                    /* Solid foreground block instead of a dull or blinking
                     * background. No global console palette changes. */
                    if (charset == CHAR_UTF8) {
                        graphic_set(0);
                        fputs("\342\226\210", stdout);
                    } else if (charset == CHAR_ASCII) {
                        graphic_set(0);
                        putchar('#');
                    } else {
                        graphic_set(2);
                        putchar(219);
                    }
                } else glyph(screen[i].ch);
                x++;
            } while (x < cols && (force || !old || screen[y * cols + x].ch != old[y * cols + x].ch || screen[y * cols + x].attr != old[y * cols + x].attr));
        }
    }
    graphic_set(0);
    if (old)
        memcpy(old, screen, (size_t)cols * rows * sizeof(Cell));
    fflush(stdout);
}

/* Activity-only updates need neither a full framebuffer comparison nor
 * a copy. Keep the shadow synchronized for the next normal redraw. */
void term_draw_cell(int x, int y)
{
    int i;
    if (x < 0 || x >= cols || y < 0 || y >= rows) return;
    if (!old || oldcols != cols || oldrows != rows) {
        term_draw();
        return;
    }
    i = y * cols + x;
    if (screen[i].ch == old[i].ch && screen[i].attr == old[i].attr)
        return;
    printf("\033[%d;%dH", y + 1, x + 1);
    colour(screen[i].attr);
    glyph(screen[i].ch);
    graphic_set(0);
    old[i] = screen[i];
    fflush(stdout);
}
