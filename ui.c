#include "home.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
Cell *screen;
int cols, rows;
static const char *domains[] = {
    "All entities", "light", "switch", "lock", "climate", "sensor",
    "binary_sensor", "select", "number", "weather", "Other"
};
#define NDOM ((int)(sizeof(domains) / sizeof(domains[0])))
#define NAV_ALERTS 0
#define NAV_ALL 1
static int domain = NAV_ALL;
static int controls, showhidden, focus, editing, dirty, demo, help;
static int top, sel, nview, confirm, navtop;
static int list_dirty = 1, screen_dirty = 1;
static int alert_sel = -1, alert_top;
static Entity *view[MAXENT];
static char query[VAL], status[320], confirmkey[KEYLEN + 1];
static const char *hidpath;
static int quit;
static Entity *level_entity;
static double level_draft;
static int level_changed;
static unsigned long status_since;
#define STATUS_SECONDS 5
#define RX_SECONDS 2
#define RX_WIDTH 6
static unsigned long rx_since;
static int rx_active, rx_phase = 3;

/* One step per nonempty polling batch, not per packet: large bursts
 * cannot wrap the spinner back to its previous frame. */
static unsigned char rx_glyph(void)
{
    return rx_active ? (unsigned char)"|/-\\"[rx_phase] : '.';
}

static unsigned char rx_attr(void)
{
    return rx_active ? 0x3a : BAR; /* bright green on cyan, dark idle */
}
static void put(int x, int y, unsigned char ch, unsigned char attr)
{
    if (x >= 0 && y >= 0 && x < cols && y < rows) {
        screen[y * cols + x].ch = ch;
        screen[y * cols + x].attr = attr;
    }
}

static void fill(int x, int y, int w, unsigned char ch, unsigned char a)
{
    int i;
    for (i = 0; i < w; i++)
        put(x + i, y, ch, a);
}

static void text(int x, int y, int w, const char *s, unsigned char a)
{
    int i;
    unsigned char c;
    for (i = 0; i < w && *s; i++) {
        c = (unsigned char)*s++;
        /* ASCII display subset, never interpret MQTT payloads as terminal control. */
        if (c >= 128) {
            while (((unsigned char)*s & 0xc0) == 0x80)
                s++;
            c = '?';
        }
        if (c < 32 || c == 127)
            c = ' ';
        put(x + i, y, c, a);
    }
}

/* A bright white frame and inverse title identify the focused pane.
 * Single-line CP437 glyphs work in every backend, including DEC graphics. */
static void box(int x, int y, int w, int h, const char *title, int active)
{
    int i;
    unsigned char border = active ? ACTIVE_BORDER : BORDER;
    if (w < 2 || h < 2)
        return;
    fill(x + 1, y, w - 2, 196, border);
    fill(x + 1, y + h - 1, w - 2, 196, border);
    put(x, y, 218, border);
    put(x + w - 1, y, 191, border);
    put(x, y + h - 1, 192, border);
    put(x + w - 1, y + h - 1, 217, border);
    for (i = y + 1; i < y + h - 1; i++) {
        put(x, i, 179, border);
        put(x + w - 1, i, 179, border);
    }
    text(x + 2, y, w - 4, title, active ? BAR : CYAN);
}

/* Navigation order: Alerts, All, custom screens, built-in domains. */
static int nav_count(void)
{
    return NDOM + cfg.nscreens + 1;
}

static const char *nav_name(int index)
{
    if (index == NAV_ALERTS) return "Alerts";
    if (index == NAV_ALL) return domains[0];
    if (index <= cfg.nscreens + 1)
        return cfg.screens[index - 2].name;
    return domains[index - cfg.nscreens - 1];
}

static int cat(const Entity *e)
{
    int i;
    size_t n;
    for (i = 1; i < NDOM - 1; i++) {
        n = strlen(domains[i]);
        if (!strncmp(e->key, domains[i], n) && e->key[n] == '/')
            return i;
    }
    return NDOM - 1;
}

static int nav_match(const Entity *e)
{
    if (domain == NAV_ALL)
        return 1;
    if (domain == NAV_ALERTS) return 0;
    if (domain <= cfg.nscreens + 1)
        return model_screen_match(e, domain - 2);
    return cat(e) == domain - cfg.nscreens - 1;
}

static int cmp(const void * a, const void * b)
{
    const Entity *e = *(Entity *const *) a, *f = *(Entity *const *) b;
    int r = strcmp(model_name(e), model_name(f));
    return r ? r : strcmp(e->key, f->key);
}

static int page(void)
{
    return rows > 11 ? rows - 11 : 1;
}

static void rebuild(void)
{
    Entity *old = sel < nview ? view[sel] : NULL;
    int i, pos = -1;
    nview = 0;
    if (domain == NAV_ALERTS) { sel = top = 0; return; }
    alert_sel = -1;
    alert_top = 0;
    for (i = 0; i < nent; i++) {
        Entity *e = ents[i];
        if (!model_visible(e) || (!showhidden && e->hidden) || (controls && !model_control(e)) || !nav_match(e))
            continue;
        if (!contains(e->key, query) && !contains(e->name, query) &&
                !contains(model_name(e), query))
            continue;
        view[nview++] = e;
    }
    qsort(view, (size_t)nview, sizeof(view[0]), cmp);
    for (i = 0; i < nview; i++)
        if (view[i] == old)
            pos = i;
    if (pos >= 0)
        sel = pos;
    if (sel >= nview)
        sel = nview - 1;
    if (sel < 0)
        sel = 0;
}

/* Selection and terminal height can change without changing the list. */
static void adjust_view(void)
{
    if (top > sel)
        top = sel;
    if (sel >= top + page())
        top = sel - page() + 1;
    if (top < 0)
        top = 0;
}

static void say(const char *s)
{
    copystr(status, sizeof(status), s);
    status_since = net_seconds();
}

static void expire_status(void)
{
    if (*status && net_seconds() - status_since >= STATUS_SECONDS) {
        status[0] = 0;
        screen_dirty = 1;
    }
}

/* Deliberate filter changes start at the first matching entity. Background
 * updates, on the other hand, preserve the selected entity when possible. */
static void reset_view(void)
{
    nview = sel = top = 0;
    list_dirty = 1;
}

/* Solid inverse-video spaces. Preserve foreground intensity when moving
 * the colour to the background; backends handle bit 7 without blinking.
 * An empty black track makes the gauge visible even on a selected row. */
static void fraction_gauge(int x, int y, int width, double fraction,
                           unsigned char colour)
{
    int count;
    unsigned char inverse;

    if (width <= 0) return;
    if (fraction < 0) fraction = 0;
    if (fraction > 1) fraction = 1;
    count = (int)(fraction * width + 0.5);
    inverse = (unsigned char)((colour & 15) << 4);
    fill(x, y, width, ' ', 0x07);
    fill(x, y, count, ' ', inverse);
}

static void gauge(int x, int y, int width, const Level *l, double value,
                  unsigned char colour)
{
    if (l->max <= l->min) return;
    fraction_gauge(x, y, width, (value - l->min) / (l->max - l->min), colour);
}

/* CP437 bullet; the terminal backend maps it to Unicode, DEC or ASCII. */
static void battery_label(int x, int y, int width, const char *label,
                          unsigned char colour)
{
    if (width < 3) return;
    put(x, y, 7, colour);
    put(x + 1, y, ' ', colour);
    text(x + 2, y, width - 2, label, colour);
}

static void draw_level(void)
{
    Level l;
    int x, y, w;
    char b[200];
    double value;
    int dimmer, preview_percent, actual_percent, offset;
    if (!level_entity) return;
    w = cols < 60 ? cols - 2 : cols - 8;
    if (w > 66) w = 66;
    x = (cols - w) / 2;
    y = (rows - 9) / 2;
    {
        int i;
        for (i = 0; i < 9; i++) fill(x, y + i, w, ' ', NORMAL);
    }
    box(x, y, w, 9, " LEVEL CONTROL ", 1);
    text(x + 2, y + 1, w - 4, model_name(level_entity), WHITE);
    if (!model_level(level_entity, &l)) {
        text(x + 2, y + 3, w - 4, "Level unavailable. Esc closes.", WARN);
        return;
    }
    value = l.kind == LEVEL_ABSOLUTE ? level_draft : l.value;
    dimmer = !strcmp(model_action(level_entity), "DIM");
    if (dimmer) {
        preview_percent = (int)(value * 100 / 255 + .5);
        actual_percent = (int)(l.value * 100 / 255 + .5);
        sprintf(b, "%s: %d%%", level_changed ? "Preview" : "Level",
                preview_percent);
        text(x + 2, y + 2, w - 4, b, brightness_colour(preview_percent));
        offset = (int)strlen(b) + 3;
        sprintf(b, "Current: %d%%", actual_percent);
        text(x + 2 + offset, y + 2, w - 4 - offset, b,
             brightness_colour(actual_percent));
        gauge(x + 2, y + 3, w - 4, &l, value,
              brightness_colour(preview_percent));
    } else {
        sprintf(b, "%s: %g   Actual: %g", l.kind == LEVEL_ABSOLUTE ? "Target" : "Level", value, l.value);
        text(x + 2, y + 2, w - 4, b, CUSTOM);
        gauge(x + 2, y + 3, w - 4, &l, value, CYAN);
    }
    if (!strcmp(model_action(level_entity), "DIM"))
        strcpy(b, "MIN 0%     MAX 100%     Fine ~0.4%");
    else if (l.step > 0) sprintf(b, "MIN %g     MAX %g     STEP %g", l.min, l.max, l.step);
    else sprintf(b, "MIN %g     MAX %g     STEP unknown", l.min, l.max);
    if (cols < 60) {
        if (dimmer) strcpy(b, "0..100%  Fine ~0.4%");
        else sprintf(b, "%g..%g Step %g", l.min, l.max, l.step);
    }
    text(x + 2, y + 4, w - 4, b, CYAN);
    if (l.kind == LEVEL_ABSOLUTE) {
        if (cols < 60)
            text(x + 2, y + 5, w - 4, dimmer ? "Arrows fine +/- coarse" : "Arrows or +/- adjust", CYAN);
        else text(x + 2, y + 5, w - 4, !strcmp(model_action(level_entity), "DIM") ?
             "Left/Right fine  +/- coarse  Home/End min/max" :
             "Left/Right or +/- 0.5 C  Home/End min/max", CYAN);
        text(x + 2, y + 6, w - 4, "Enter Apply   Esc Cancel", WHITE);
        if (level_changed) text(x + 2, y + 7, w - 4, "Preview only - not yet sent", CUSTOM);
    } else {
        text(x + 2, y + 5, w - 4, cols < 60 ? "Arrows or +/- send step" : "Left/Right or +/- sends one device step", CYAN);
        text(x + 2, y + 6, w - 4, "Live telemetry; Enter/Esc closes", WHITE);
        text(x + 2, y + 7, w - 4, status, CUSTOM);
    }
}

/* Alerts are a read-only view, apart from acknowledging event history. */
static void draw_alerts(int x, int w)
{
    int i, y, count = alert_rows();
    char b[400], detail[KEYLEN + 1];
    if (alert_sel >= count) alert_sel = -1;
    if (alert_top > count - page()) alert_top = count - page();
    if (alert_top < 0) alert_top = 0;
    if (alert_sel >= 0) {
        if (alert_top > alert_sel) alert_top = alert_sel;
        if (alert_sel >= alert_top + page()) alert_top = alert_sel - page() + 1;
    }
    sprintf(b, "%lu active / %d events%s", alert_active_count(), alert_event_count(),
            alert_active_count() > MAXALERT ? " (active list capped)" : "");
    text(x + 2, 3, w - 4, b, CYAN);
    for (i = 0; i < page() && alert_top + i < count; i++) {
        y = 4 + i;
        alert_row(alert_top + i, b, sizeof(b), detail, sizeof(detail));
        if (!focus && alert_top + i == alert_sel) {
            fill(x + 1, y, w - 2, ' ', SEL);
            text(x + 2, y, w - 4, b, SEL);
        } else {
            text(x + 2, y, w - 4, b, WHITE);
        }
    }
    if (!count) text(x + 2, 5, w - 4, "No active conditions or recent events.", WHITE);
    box(0, rows - 6, cols, 4, " ALERT DETAIL ", 0);
    if (!focus && alert_row(alert_sel, b, sizeof(b), detail, sizeof(detail))) {
        text(2, rows - 5, cols - 4, detail, WHITE);
        text(2, rows - 4, cols - 4, b, WHITE);
    } else if (count) {
        text(2, rows - 5, cols - 4, "Use arrow keys in Alerts to select an entry.", CYAN);
    }
    if (!demo && !mqtt_ready)
        text(2, rows - 4, cols - 4, "Offline: conditions may be stale.", WARN);
}

static void draw(void)
{
    int x, y, i, left, w, sw, nw, aw, tw, dx, first, percent, gw;
    int rx_width = demo ? 0 : RX_WIDTH;
    double battery;
    char b[400];
    Entity *e;
    unsigned char a, state_attr;
    const char *message;
    Level l;
    for (y = 0; y < rows; y++)
        fill(0, y, cols, ' ', NORMAL);
    if (cols < 32 || rows < 16) {
        text(0, 0, cols, "HOME: 32x16 minimum. Q quits.", WARN);
        return;
    }
    if (domain == NAV_ALERTS && (cols >= 60 || !focus)) alert_mark_seen();
    fill(0, 0, cols, ' ', BAR);
    text(1, 0, cols - rx_width - (demo ? 2 : 1), cols < 60 ? "H O M E  /  0.8.2" : "H O M E  /  0.8.2     ::     DOMESTIC TELEMETRY SYSTEM", BAR);
    if (domain == NAV_ALERTS)
        sprintf(b, "%s:%u  |  %s  |  %d entities%s", cfg.host, cfg.port,
                demo ? "DEMO" : mqtt_error, nent, overflow ? " [LIMIT]" : "");
    else
        sprintf(b, "%s:%u  |  %s  |  %d/%d entities%s", cfg.host, cfg.port,
                demo ? "DEMO" : mqtt_error, nview, nent, overflow ? " [LIMIT]" : "");
    if (cols < 60) sprintf(b, "%s %d/%d%s", demo ? "DEMO" : mqtt_ready ? "LIVE" : "OFFLINE", nview, nent, overflow ? " !" : "");
    text(1, 1, cols - 2, b, (demo || mqtt_ready) ? GOOD : WARN);
    sprintf(b, "ALERTS %lu/%d", alert_active_count(), alert_event_count());
    i = (int)strlen(b);
    if (cols >= 80) {
        fill(cols - rx_width - i - 2, 0, i + 1, ' ', BAR);
        text(cols - rx_width - i - 1, 0, i, b,
             alert_unread() ? 0x3c : BAR);
    } else {
        fill(cols - i - 1, 1, i + 1, ' ', NORMAL);
        text(cols - i - 1, 1, i, b,
             alert_unread() ? BAD : WHITE);
    }
    if (!demo) {
        text(cols - 5, 0, 3, "RX ", BAR);
        put(cols - 2, 0, rx_glyph(), rx_attr());
    }
    left = cols / 5;
    if (left < 17)
        left = 17;
    if (left > 25)
        left = 25;
    if (cols < 60) left = focus ? cols : 0;
    x = left;
    w = cols - x;
    if (left) {
        box(0, 2, left, rows - 8, " SCREENS ", focus);
        if (domain < navtop)
            navtop = domain;
        if (domain >= navtop + rows - 10)
            navtop = domain - (rows - 11);
        if (navtop > nav_count() - (rows - 10))
            navtop = nav_count() - (rows - 10);
        if (navtop < 0)
            navtop = 0;
        first = navtop;
        for (i = first; i < nav_count() && i - first < rows - 10; i++) {
            int custom = i > 1 && i <= cfg.nscreens + 1;
            a = i == domain ? (focus ? (custom ? CUSTOM_SEL : SEL) : INACTIVE_SEL)
                            : (custom ? CUSTOM : CYAN);
            fill(1, 3 + i - first, left - 2, ' ', a);
            if (custom) put(1, 3 + i - first, '>', a);
            if (i == NAV_ALERTS) {
                /* Keep the white/red text distinct from normal cyan categories,
                 * with a dark background when this is the inactive selection. */
                a = (unsigned char)((i == domain ? (focus ? 0x30 : 0x00) : 0x10) |
                                   (alert_unread() ? 12 : 15));
                fill(1, 3 + i - first, left - 2, ' ', a);
                sprintf(b, "Alerts (%lu)", alert_active_count() + alert_event_count());
                text(2, 3 + i - first, left - 3, b, a);
            } else text(2, 3 + i - first, left - 3, nav_name(i), a);
        }
        if (first > 0)
            put(left - 2, 2, '^', ACTIVE_BORDER);
        if (i < nav_count())
            put(left - 2, rows - 7, 'v', ACTIVE_BORDER);
    }
    if (cols < 60 && focus) {
        box(0, rows - 6, cols, 4, " SELECT SCREEN ", 0);
        text(2, rows - 5, cols - 4, nav_name(domain), WHITE);
        text(2, rows - 4, cols - 4, "Enter or Tab to open", CYAN);
        goto footer;
    }
    sprintf(b, " %.47s ", domain == NAV_ALL ? "ENTITIES" : nav_name(domain));
    box(x, 2, w, rows - 8, b, !focus);
    if (domain == NAV_ALERTS) {
        draw_alerts(x, w);
        goto footer;
    }
    dx = x + 2;
    aw = cols < 60 ? 0 : 8;
    tw = cols >= 100 ? 17 : 0;
    sw = (w - 5 - aw - tw) / 3;
    if (sw < 12)
        sw = 12;
    nw = w - 5 - aw - tw - sw;
    text(dx, 3, nw, "DEVICE", CYAN);
    text(dx + nw, 3, sw, "STATE", CYAN);
    if (tw)
        text(dx + nw + sw, 3, tw, "NOW / TARGET", CYAN);
    text(dx + nw + sw + tw, 3, aw, "ACTION", CYAN);
    for (i = 0; i < page() && top + i < nview; i++) {
        e = view[top + i];
        y = 4 + i;
        /* The inactive pane has no row highlight. Keep the selection
         * index so focus can return to the same entity. */
        a = !focus && top + i == sel ? SEL : NORMAL;
        if (a == SEL)
            fill(x + 1, y, w - 2, ' ', a);
        if (e->hidden)
            put(dx + nw - 1, y, '*', a);
        text(dx, y, nw - 1, model_name(e), a);
        state_attr = a;
        if (a != SEL) {
            if (!strcmp(e->state, "unavailable"))
                state_attr = BAD;
            else if (!strcmp(e->state, "on") || !strcmp(e->state, "locked"))
                state_attr = GOOD;
        }
        if (model_battery(e, &battery)) {
            sprintf(b, "%g%%", battery);
            state_attr = (a & 0x70) | (battery_colour(battery) & 15);
            battery_label(dx + nw, y, sw - 1, b, state_attr);
            if (tw)
                fraction_gauge(dx + nw + sw, y, tw - 2, battery / 100.0,
                               state_attr);
        } else if (model_brightness(e, &percent)) {
            sprintf(b, "%s %d%%", e->state, percent);
            state_attr = (a & 0x70) | (brightness_colour(percent) & 15);
            text(dx + nw, y, sw - 1, b, state_attr);
            if (tw && model_level(e, &l))
                gauge(dx + nw + sw, y, tw - 2, &l, l.value, state_attr);
        } else {
            text(dx + nw, y, sw - 1, e->state, state_attr);
            if (tw && (*e->now || *e->target)) {
                if (*e->target) sprintf(b, "%.7s / %.7s", e->now, e->target);
                else sprintf(b, "%.15s", e->now);
                text(dx + nw + sw, y, tw - 1, b, a);
            }
        }
        text(dx + nw + sw + tw, y, aw, model_action(e), a);
    }
    box(0, rows - 6, cols, 4, " SIGNAL / DEVICE DETAIL ", 0);
    if (nview) {
        e = view[sel];
        text(2, rows - 5, cols - 4, e->key, WHITE);
        if (*e->target)
            sprintf(b, "State: %.75s   Now: %.40s   Target: %.40s", e->state, e->now, e->target);
        else if (*e->now && strncmp(e->key, "light/", 6))
            sprintf(b, "State: %.75s   Now: %.40s", e->state, e->now);
        else sprintf(b, "State: %.75s", e->state);
        gw = (cols - 4) / (cols < 60 ? 4 : 3);
        if (gw > 30) gw = 30;
        if (model_battery(e, &battery)) {
            sprintf(b, "Battery: %g%%", battery);
            battery_label(2, rows - 4, cols - gw - 5, b, battery_colour(battery));
            fraction_gauge(cols - gw - 2, rows - 4, gw, battery / 100.0,
                           battery_colour(battery));
        } else if (model_level(e, &l)) {
            if (!strcmp(model_action(e), "DIM"))
                sprintf(b, "Level %d%%  F7 Adjust", (int)(l.value * 100 / 255 + .5));
            else if (!strcmp(model_action(e), "TEMP"))
                sprintf(b, "Now %.12s / Target %g  F7 Adjust", e->now, l.value);
            else sprintf(b, "%g [%g..%g]  F7 Adjust", l.value, l.min, l.max);
            if (cols < 60) {
                if (!strcmp(model_action(e), "DIM"))
                    sprintf(b, "Level %d%%", (int)(l.value * 100 / 255 + .5));
                else if (!strcmp(model_action(e), "TEMP"))
                    sprintf(b, "%.7s / %g C", e->now, l.value);
                else sprintf(b, "%g [%g..%g]", l.value, l.min, l.max);
            }
            state_attr = model_brightness(e, &percent) ?
                         brightness_colour(percent) : CYAN;
            text(2, rows - 4, cols - gw - 5, b, state_attr);
            gauge(cols - gw - 2, rows - 4, gw, &l, l.value, state_attr);
        } else text(2, rows - 4, cols - 4, b, CYAN);
    }
footer:
    sprintf(b, "%s%s%s  /%s%s", controls ? "CTL " : "ALL ", showhidden ? "HIDDEN " : "", dirty ? "UNSAVED " : "", query, editing ? "_" : "");
    if (confirm)
        message = "UNLOCK? Y confirms; any other key cancels";
    else if (help && cols < 60)
        message = focus ? "J/K move U/D page Enter open" :
                  domain == NAV_ALERTS ? "Enter ack; A ack all; V back" :
                  "Space toggle; +/- adjust; V alerts";
    else if (help)
        message = "Tab panels; +/- adjust; F7 level; F8 alerts; R reconnect";
    else if (domain == NAV_ALERTS && !*status && cols < 60)
        message = "Enter ack; A ack all; V back";
    else if (domain == NAV_ALERTS && !*status)
        message = "Enter acknowledge event; F9 acknowledge all; F8 return";
    else if (editing || !*status)
        message = b;
    else
        message = status;
    text(1, rows - 2, cols - 2, message, confirm ? WARN : CYAN);
    fill(0, rows - 1, cols, ' ', BAR);
    if (cols < 60)
        text(0, rows - 1, cols, focus ? " Tab/Enter Open J/K Move ? Q" :
             domain == NAV_ALERTS ? " Tab Views J/K Move V Back ? Q" :
             " Tab Views / Find Enter +/- ? Q", BAR);
    else text(0, rows - 1, cols, domain == NAV_ALERTS ?
         " F1 Help Enter Ack F9 Ack all F8 Back F10 Quit" :
         " F1 Help F2 Find F3 Ctl F4 Hide F5 Show F6 Save F7 Level F8 Alerts F10 Quit", BAR);
    draw_level();
}

static void publish_command(Entity *e, const char *t, const char *p)
{
    char b[320];
    if (demo) {
        sprintf(b, "DEMO (not sent): %.210s = %.70s", t, p);
        say(b);
        return;
    }
    if (!mqtt_ready) {
        say("Offline: command not sent. R reconnects.");
        return;
    }
    if (mqtt_publish(t, p) < 0) {
        say("Publish failed.");
        return;
    }
    /* QoS 0 has no application-level acknowledgement. Never wait here. */
    sprintf(b, "Sent (unconfirmed): %.180s = %.70s", model_name(e), p);
    say(b);
}

static void sendcmd(Entity *e, int k)
{
    char t[KEYLEN + 40], p[VAL];
    if (!model_command(e, k, t, sizeof(t), p, sizeof(p))) {
        say("Action unavailable for this state/device.");
        return;
    }
    publish_command(e, t, p);
}

static void level_key(int k)
{
    Level l;
    char t[KEYLEN + 40], p[VAL];
    double delta, ticks, lower, upper;
    Entity *e = level_entity;
    if (k == 27 || k == K_F7 || k == K_F10) {
        level_entity = NULL;
        say("Level control closed.");
        return;
    }
    if (!model_level(e, &l)) {
        if (k == '\r' || k == '\n') level_entity = NULL;
        return;
    }
    if (l.kind == LEVEL_RELATIVE) {
        if (k == '\r' || k == '\n') level_entity = NULL;
        else if (k == '+' || k == K_RIGHT || k == K_UP) {
            if (l.value < l.max) sendcmd(e, '+');
            else say("Already at maximum.");
        } else if (k == '-' || k == K_LEFT || k == K_DOWN) {
            if (l.value > l.min) sendcmd(e, '-');
            else say("Already at minimum.");
        }
        return;
    }
    if (k == '\r' || k == '\n') {
        level_entity = NULL;
        if (!level_changed) { say("Level unchanged."); return; }
        if (model_level_command(e, level_draft, t, sizeof(t), p, sizeof(p)))
            publish_command(e, t, p);
        else say("Level no longer available or outside range.");
        return;
    }
    delta = !strcmp(model_action(e), "DIM") ? 26 : l.step;
    /* Work in units of the device step, preserving fractional setpoints. */
    ticks = level_draft / l.step;
    lower = (int)ticks * l.step;
    upper = lower + (ticks != (int)ticks ? l.step : 0);
    if (k == K_HOME) level_draft = l.min;
    else if (k == K_END) level_draft = l.max;
    else if (k == K_RIGHT || k == K_UP) level_draft = lower + l.step;
    else if (k == K_LEFT || k == K_DOWN) level_draft = upper - l.step;
    else if (k == '+') level_draft = lower + delta;
    else if (k == '-') level_draft = upper - delta;
    else return;
    if (level_draft < l.min) level_draft = l.min;
    if (level_draft > l.max) level_draft = l.max;
    level_changed = 1;
}

static int save(void)
{
    if (demo) {
        say("Demo: no hidden list written.");
        dirty = 0;
        return 1;
    }
    if (!hidden_save(hidpath)) {
        say("Cannot save hidden list; X quits without saving.");
        return 0;
    }
    dirty = 0;
    say("Hidden list saved.");
    return 1;
}

static void key(int k)
{
    Entity *e = nview ? view[sel] : NULL;
    int i;
    Level l;
    if (!k)
        return;
    screen_dirty = 1;
    status[0] = 0;
    if (level_entity) {
        level_key(k);
        return;
    }
    if (confirm) {
        confirm = 0;
        if (k == 'y' || k == 'Y') {
            for (i = 0; i < nent; i++)
                if (!strcmp(ents[i]->key, confirmkey)) {
                    sendcmd(ents[i], 'o');
                    return;
                }
        }
        say("Unlock cancelled.");
        return;
    }
    if (editing) {
        i = (int)strlen(query);
        if (k == 27 || k == '\r' || k == '\n') {
            editing = 0;
            say("");
        } else if (k == K_BACK && i)
            query[i - 1] = 0;
        else if (k >= 32 && k < 127 && i < VAL - 1) {
            query[i] = (char)k;
            query[i + 1] = 0;
        }
        reset_view();
        return;
    }
    if (k >= 0 && k < 128)
        k = tolower(k);
    if (k == K_F10 || k == 'q') {
        if (!dirty || save())
            quit = 1;
        return;
    }
    if (k == 'x') {
        quit = 1;
        return;
    }
    if (k == K_F1 || k == '?') {
        help = !help;
        return;
    }
    help = 0;
    if (k == K_F8 || k == 'v') {
        domain = domain == NAV_ALERTS ? NAV_ALL : NAV_ALERTS;
        focus = 0;
        alert_sel = -1;
        alert_top = 0;
        reset_view();
        return;
    }
    if (domain == NAV_ALERTS && (k == '\r' || k == '\n')) {
        if (focus) focus = 0;
        else if (alert_sel >= 0) {
            alert_ack(alert_sel);
            alert_sel = -1;
        }
        return;
    }
    if (domain != NAV_ALERTS && (k == K_F7 || k == '\r' || k == '\n')) {
        if (focus && (k != K_F7 || cols < 60)) { focus = 0; return; }
        if (model_level(e, &l)) {
            level_entity = e;
            level_draft = l.value;
            level_changed = 0;
        } else say("No level control or range telemetry for this device.");
        return;
    }
    if (domain != NAV_ALERTS && (k == K_F2 || k == '/')) {
        if (cols < 60) focus = 0;
        editing = 1;
        return;
    }
    if (k == 27) {
        query[0] = 0;
        alert_sel = -1;
        reset_view();
        return;
    }
    if (k == '\t' || k == K_LEFT || k == K_RIGHT) {
        focus = k == K_LEFT ? 1 : k == K_RIGHT ? 0 : !focus;
        if (domain == NAV_ALERTS && focus) alert_sel = -1;
        return;
    }
    if (focus && (k == K_UP || k == K_DOWN || k == 'j' || k == 'k' ||
                k == K_PGUP || k == K_PGDN || k == 'u' || k == 'd' || k == K_HOME || k == K_END)) {
        /* Page and endpoint keys work in the navigation pane too. */
        if (k == K_HOME) domain = 0;
        else if (k == K_END) domain = nav_count() - 1;
        else if (k == K_PGUP || k == 'u') {
            domain -= rows > 10 ? rows - 10 : 1;
            if (domain < 0) domain = 0;
        } else if (k == K_PGDN || k == 'd') {
            domain += rows > 10 ? rows - 10 : 1;
            if (domain >= nav_count()) domain = nav_count() - 1;
        } else {
            domain = (domain + (k == K_UP || k == 'k' ? nav_count() - 1 : 1)) % nav_count();
        }
        alert_sel = -1;
        alert_top = 0;
        reset_view();
        return;
    }
    if (cols < 60 && focus) return;
    if (domain == NAV_ALERTS && k != 'r') {
        int count = alert_rows();
        if (k == K_F9 || k == 'a') {
            alert_ack_all();
            alert_sel = -1;
        } else if (count && (k == K_UP || k == 'k' || k == K_DOWN || k == 'j' ||
                   k == K_PGUP || k == K_PGDN || k == 'u' || k == 'd' || k == K_HOME || k == K_END)) {
            if (k == K_HOME) alert_sel = 0;
            else if (k == K_END) alert_sel = count - 1;
            else if (alert_sel < 0) alert_sel = alert_top;
            else if (k == K_UP || k == 'k') alert_sel--;
            else if (k == K_DOWN || k == 'j') alert_sel++;
            else if (k == K_PGUP || k == 'u') alert_sel -= page();
            else if (k == K_PGDN || k == 'd') alert_sel += page();
            if (alert_sel < 0) alert_sel = 0;
            if (alert_sel >= count) alert_sel = count - 1;
        }
        return;
    }
    if (k == K_UP || k == 'k') {
        if (sel > 0)
            sel--;
    } else if (k == K_DOWN || k == 'j') {
        if (sel + 1 < nview)
            sel++;
    } else if (k == K_PGUP || k == 'u') {
        sel -= page();
        if (sel < 0)
            sel = 0;
    } else if (k == K_PGDN || k == 'd') {
        sel += page();
        if (sel >= nview)
            sel = nview ? nview - 1 : 0;
    } else if (k == K_HOME)
        sel = 0;
    else if (k == K_END)
        sel = nview ? nview - 1 : 0;
    else if (k == K_F3 || k == 'f') {
        controls = !controls;
        reset_view();
    } else if (k == K_F4 || k == 'h') {
        if (e) {
            if (hidden_toggle(e)) {
                dirty = 1;
                say(e->hidden ? "Entity hidden (F5 reveals; F6 saves)." : "Entity unhidden (F6 saves).");
            } else say("Cannot hide entity: hidden list full or out of memory.");
        }
    } else if (k == K_F5 || k == 'a') {
        showhidden = !showhidden;
        list_dirty = 1;
        say(showhidden ? "Showing hidden entities (* marks hidden)." : "Hidden entities excluded.");
    } else if (k == K_F6 || k == 's')
        save();
    else if (k == 'r' && !demo) {
        mqtt_close();
        reset_view();
        model_clear();
        mqtt_open();
        say("");
    } else if (k == 'o') {
        if (e && cat(e) == 3 && !strcmp(e->state, "locked") && (demo || mqtt_ready)) {
            copystr(confirmkey, sizeof(confirmkey), e->key);
            confirm = 1;
        } else say("Unlock unavailable.");
    } else if (k == ' ' || k == '+' || k == '-' || k == 'l')
        sendcmd(e, k);
}

static void sample(const char *id, const char *label, const char *state)
{
    char b[KEYLEN + 40];
    sprintf(b, "house/%s/friendly_name", id);
    model_message(b, label);
    sprintf(b, "house/%s/state", id);
    model_message(b, state);
}

static void samples(void)
{
    sample("light/kitchen", "Kitchen lights", "on");
    model_message("house/light/kitchen/brightness", "128");
    model_message("house/light/kitchen/supported_color_modes", "[\"brightness\"]");
    sample("lock/front", "Front door", "locked");
    sample("climate/nest_thermostat", "Nest thermostat", "heat");
    model_message("house/climate/nest_thermostat/current_temperature", "21.5");
    model_message("house/climate/nest_thermostat/temperature", "22");
    sample("sensor/outside", "Outdoor temperature", "-5.2");
    sample("binary_sensor/furnace", "Furnace running", "on");
    sample("switch/laundry", "Laundry switch", "off");
    sample("select/washer_cycle", "Washer cycle", "normal");
    sample("number/dishwasher_delay", "Dishwasher delay", "0");
    model_message("house/number/dishwasher_delay/min", "0");
    model_message("house/number/dishwasher_delay/max", "24");
    model_message("house/number/dishwasher_delay/step", "1");
    sample("weather/home", "Weather", "cloudy");
    sample("sensor/freezer", "Freezer temperature", "-18");
    sample("sensor/front_battery", "Front door battery", "82");
    sample("sensor/back_battery", "Back door battery", "14");
    sample("binary_sensor/samsung_washer_running", "Samsung washer running", "on");
    model_message_live("house/binary_sensor/samsung_washer_running/state", "off", 0);
}

/* Consume model invalidations once per batch of MQTT packets.  The
 * connection header, resize and status timer are independent of the model. */
static int refresh(void)
{
    static int last_ready = -1;
    static const char *last_error;
    unsigned changes;
    int rx_changed = 0, messages;
    int resized = term_size();
    if (resized < 0) return -1;
    if (resized) screen_dirty = 1;
    if (!demo) {
        messages = mqtt_poll();
        if (messages > 0 && mqtt_ready) {
            rx_phase = (rx_phase + 1) & 3;
            rx_active = rx_changed = 1;
            rx_since = net_seconds();
        } else if (rx_active && (!mqtt_ready ||
                   net_seconds() - rx_since >= RX_SECONDS)) {
            rx_active = 0;
            rx_changed = 1;
        }
    }
    if (last_ready != mqtt_ready || last_error != mqtt_error) {
        last_ready = mqtt_ready;
        last_error = mqtt_error;
        screen_dirty = 1;
    }
    expire_status();
    alert_refresh(); /* Already internally guarded by its own dirty flag. */
    changes = model_take_changes();
    if (changes & MODEL_LIST) list_dirty = 1;
    if (changes & MODEL_DISPLAY) screen_dirty = 1;
    if (list_dirty) {
        rebuild();
        list_dirty = 0;
        screen_dirty = 1;
    }
    if (screen_dirty) {
        adjust_view();
        draw();
        term_draw();
        screen_dirty = 0;
    } else if (rx_changed && cols >= 32 && rows >= 16) {
        put(cols - 2, 0, rx_glyph(), rx_attr());
        term_draw_cell(cols - 2, 0);
    }
    return 0;
}

int main(int argc, char **argv)
{
    int i, k;
    const char *conf = NULL;
    char err[256];
    hidpath = "HOME.HID";
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--demo"))
            demo = 1;
        else if (!strncmp(argv[i], "--charset=", 10)) {
            if (!term_charset(argv[i] + 10)) {
                fprintf(stderr, "Invalid charset: %s (see --help)\n", argv[i] + 10);
                return 1;
            }
        } else if (!strcmp(argv[i], "-c") && i + 1 < argc)
            conf = argv[++i];
        else if (!strcmp(argv[i], "-H") && i + 1 < argc)
            hidpath = argv[++i];
        else {
#ifdef HOME_DOS
            printf("HOME 0.8.2: HOME [-c home.cfg] [-H HOME.HID] [--demo] [--charset=auto|cp437|ascii]\n");
#else
            printf("HOME 0.8.2: home [-c ~/.home.cfg] [-H HOME.HID] [--demo] [--charset=auto|utf8|vt100|ascii]\n");
#endif
            return strcmp(argv[i], "--help") != 0;
        }
    }
    if (!conf && !demo)
        conf = platform_config_path();
    if (!conf && !demo) {
        fprintf(stderr, "HOME is unset or too long; specify -c path\n");
        return 1;
    }
    if (demo) {
        if (conf && !config_load(conf, err, sizeof(err))) {
            fprintf(stderr, "%s: %s\n", conf, err);
            return 1;
        }
        copystr(cfg.host, sizeof(cfg.host), "demo.local");
        cfg.port = 1883;
        samples();
    } else {
        if (!config_load(conf, err, sizeof(err))) {
            fprintf(stderr, "%s: %s\n", conf, err);
            return 1;
        }
        hidden_load(hidpath);
    }
    if (!term_open()) {
        fprintf(stderr, "Interactive terminal required\n");
        return 1;
    }
    if (!demo)
        mqtt_open();
    while (!quit && !term_quit()) {
        if (refresh() < 0) {
            say("Out of screen memory");
            break;
        }
        k = term_key(80);
        key(k);
    }
    if (!demo)
        mqtt_close();
    term_close();
    model_clear();
    config_clear();
    free(screen);
    return 0;
}
