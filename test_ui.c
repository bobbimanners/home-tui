/* Deterministic UI invalidation test: no real terminal, network or clock. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
static int sorts;
static void count_sort(void *base, size_t n, size_t size,
                       int (*cmpfn)(const void *, const void *))
{
    sorts++;
    qsort(base, n, size, cmpfn);
}
#define qsort count_sort
#define main home_main
#include "ui.c"
#undef main
#undef qsort
static int draws, cells, polls, resize, pending, invalidations;
static unsigned long seconds;
int mqtt_ready;
const char *mqtt_error = "Not connected";
int mqtt_open(void) { return 0; }
int mqtt_poll(void) { int n = pending; pending = 0; polls++; return n; }
int mqtt_publish(const char *a, const char *b) { (void)a; (void)b; return 0; }
void mqtt_close(void) { mqtt_ready = 0; }
unsigned long net_seconds(void) { return seconds; }
const char *platform_config_path(void) { return NULL; }
int term_charset(const char *s) { (void)s; return 1; }
int term_open(void) { return 1; }
int term_size(void) { int r = resize; resize = 0; return r; }
void term_close(void) {}
int term_key(int ms) { (void)ms; return 0; }
int term_quit(void) { return 0; }
void term_invalidate(void) { invalidations++; }
void term_draw(void) { draws++; }
void term_draw_cell(int x, int y) { assert(x == cols - 2 && y == 0); cells++; }

int main(void)
{
    int i, d, s;
    cols = 50; rows = 27;
    screen = malloc(80 * 30 * sizeof(Cell));
    assert(screen);
    model_message("house/light/a/state", "off");
    model_message("house/light/b/state", "off");
    assert(refresh() == 0 && draws == 1 && sorts == 1 && nview == 2);
    for (i = 0; i < 100; i++) {
        model_message("house/light/a/state", "off");
        key(0);
        assert(refresh() == 0);
    }
    assert(polls == 101 && draws == 1 && sorts == 1);
    model_message("house/light/a/state", "on");
    model_message("house/light/a/brightness", "128");
    assert(refresh() == 0 && draws == 2 && sorts == 1);
    key('j');
    assert(refresh() == 0 && draws == 3 && sorts == 1 && sel == 1);
    model_message("house/light/b/friendly_name", "A first");
    assert(refresh() == 0 && draws == 4 && sorts == 2 && sel == 0);
    key('/'); key('z'); key('\r');
    assert(refresh() == 0 && draws == 5 && sorts == 3 && nview == 0);
    key(27);
    assert(refresh() == 0 && nview == 2);
    key('h');
    assert(refresh() == 0 && nview == 1);
    key('a');
    assert(refresh() == 0 && nview == 2);
    d = draws; s = sorts;
    seconds += STATUS_SECONDS - 1;
    assert(refresh() == 0 && draws == d && sorts == s);
    seconds++;
    assert(refresh() == 0 && draws == d + 1 && !*status && sorts == s);
    resize = 1; cols = 80;
    assert(refresh() == 0 && draws == d + 2 && sorts == s);
    mqtt_ready = 1; mqtt_error = "LIVE";
    assert(refresh() == 0 && draws == d + 3 && sorts == s);
    /* Duplicate PUBLISH traffic advances the spinner without rebuilding
     * or comparing the full framebuffer. No traffic means no animation. */
    assert(screen[cols - 2].ch == '.');
    pending = 4;
    assert(refresh() == 0 && draws == d + 3 && sorts == s && cells == 1);
    assert(screen[cols - 2].ch == '|');
    pending = 8;
    assert(refresh() == 0 && draws == d + 3 && sorts == s && cells == 2);
    assert(screen[cols - 2].ch == '/');
    assert(refresh() == 0 && cells == 2);
    seconds += RX_SECONDS;
    assert(refresh() == 0 && cells == 3 && screen[cols - 2].ch == '.');
    assert(refresh() == 0 && cells == 3 && draws == d + 3);
    pending = 1;
    assert(refresh() == 0 && cells == 4 && rx_active);
    mqtt_ready = 0; mqtt_error = "Offline";
    assert(refresh() == 0 && draws == d + 4 && sorts == s && !rx_active);
    model_clear(); reset_view();
    assert(refresh() == 0 && !nview && draws == d + 5);
    /* Refresh must bypass modal key handling and preserve UI state. */
    d = draws; s = sorts;
    editing = confirm = help = 1;
    strcpy(query, "abc");
    strcpy(status, "unchanged");
    key('\f');
    assert(editing && confirm && help && !strcmp(query, "abc"));
    assert(!strcmp(status, "unchanged") && invalidations == 1);
    assert(refresh() == 0 && draws == d + 1 && sorts == s);
    assert(refresh() == 0 && draws == d + 1 && invalidations == 1);
    free(screen); config_clear();
    puts("UI dirty flags: idle and duplicate updates skip sort/draw; changes, keys, timers, resize and connection redraw: OK");
    return 0;
}
