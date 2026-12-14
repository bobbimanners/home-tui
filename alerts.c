#include "home.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>

/* No platform dependencies. Active conditions are derived from telemetry;
 * event entries own their strings and survive a model reset/reconnect. */
typedef struct {
    char pattern[VAL], op[VAL], value[VAL], message[VAL];
    int transition;
} AlertRule;
typedef struct {
    const Entity *entity;
    const AlertRule *rule;
} Active;
typedef struct {
    char key[KEYLEN + 1], message[VAL], stamp[8];
} Event;
static AlertRule *rules[MAXALERTRULE];
static Active active[MAXALERT];
static Event *events[MAXALERT];
static int nrules, nactive, nevents, changed = 1;
static unsigned long active_total;
static int unread;
static double battery_low = 20, battery_medium = 60;

static int same(const char *a, const char *b)
{
    while (*a && *b && tolower((unsigned char)*a) ==
           tolower((unsigned char)*b)) { a++; b++; }
    return !*a && !*b;
}

static int number(const char *s, double *v)
{
    char *end;
    *v = strtod(s, &end);
    return end != s && !*end && *v >= -1000000 && *v <= 1000000;
}

/* Unanchored case-insensitive glob, '*' matches zero or more characters.
 * Iterative backtracking, no recursion or regex dependency. */
static int match(const char *s, const char *p)
{
    const char *start, *a, *b, *star, *retry;
    if (!strchr(p, '*')) return contains(s, p);
    for (start = s; ; start++) {
        a = start; b = p; star = retry = NULL;
        for (;;) {
            if (!*b) return 1;
            if (*b == '*') { star = ++b; retry = a; }
            else if (*a && tolower((unsigned char)*a) ==
                     tolower((unsigned char)*b)) { a++; b++; }
            else if (star && *retry) { a = ++retry; b = star; }
            else break;
        }
        if (!*start) break;
    }
    return 0;
}

static int matches(const Entity *e, const AlertRule *r)
{
    return match(e->key, r->pattern) || match(e->name, r->pattern);
}

/* Quoted or unquoted tokens; no escapes. The final label can be quoted. */
static int token(const char **src, char *out, size_t size)
{
    const char *p = *src;
    size_t n = 0;
    int quoted;
    while (isspace((unsigned char)*p)) p++;
    quoted = *p == '"';
    if (quoted) p++;
    while (*p && (quoted ? *p != '"' : !isspace((unsigned char)*p))) {
        if (n + 1 >= size) return 0;
        out[n++] = *p++;
    }
    if (quoted) {
        if (*p != '"') return 0;
        p++;
        if (*p && !isspace((unsigned char)*p)) return 0;
    }
    out[n] = 0;
    while (isspace((unsigned char)*p)) p++;
    *src = p;
    return n != 0;
}

int alert_config(const char *p)
{
    char command[32], arg[VAL], from[VAL];
    AlertRule r, *entry;
    double v;
    if (!token(&p, command, sizeof(command))) return 0;
    if (!strcmp(command, "battery_low") || !strcmp(command, "battery_medium")) {
        if (!token(&p, arg, sizeof(arg)) || *p || !number(arg, &v) ||
            v < 0 || v > 100) return 0;
        if (!strcmp(command, "battery_low")) {
            if (v > battery_medium) return 0;
            battery_low = v;
        } else {
            if (v < battery_low) return 0;
            battery_medium = v;
        }
        changed = 1;
        return 1;
    }
    memset(&r, 0, sizeof(r));
    r.transition = !strcmp(command, "alert_transition");
    if (!r.transition && strcmp(command, "alert_state")) return 0;
    if (nrules == MAXALERTRULE || !token(&p, r.pattern, sizeof(r.pattern)) ||
        !token(&p, from, sizeof(from)) ||
        !token(&p, r.value, sizeof(r.value))) return 0;
    /* Equality shorthand: alert_state door open "Door open". */
    if (!*p && !r.transition && !strchr("=<>!", from[0])) {
        copystr(r.message, sizeof(r.message), r.value);
        copystr(r.value, sizeof(r.value), from);
        strcpy(from, "=");
    } else if (!token(&p, r.message, sizeof(r.message)) || *p) return 0;
    if (!r.transition) {
        if (strcmp(from, "=") && strcmp(from, "==") && strcmp(from, "!=") &&
            strcmp(from, "<") && strcmp(from, "<=") && strcmp(from, ">") &&
            strcmp(from, ">=")) return 0;
        if ((from[0] == '<' || from[0] == '>') && !number(r.value, &v)) return 0;
    }
    copystr(r.op, sizeof(r.op), from);
    entry = malloc(sizeof(r));
    if (!entry) return 0;
    *entry = r;
    rules[nrules++] = entry;
    changed = 1;
    return 1;
}

void alert_ack_all(void)
{
    while (nevents) free(events[--nevents]);
}

void alert_config_clear(void)
{
    int i;
    for (i = 0; i < nent; i++)
        memset(ents[i]->alert_flags, 0, sizeof(ents[i]->alert_flags));
    while (nrules) free(rules[--nrules]);
    alert_ack_all();
    nactive = 0;
    active_total = 0;
    unread = 0;
    battery_low = 20; battery_medium = 60;
    changed = 1;
}

unsigned char battery_colour(double value)
{
    return value <= battery_low ? BAD : value <= battery_medium ? WARN : GOOD;
}

void alert_changed(void) { changed = 1; }

void alert_reset_baselines(void)
{
    int i;
    for (i = 0; i < nent; i++) ents[i]->alert_baseline = 0;
}

static int condition(const Entity *e, const AlertRule *r)
{
    double a, b;
    if (!matches(e, r)) return 0;
    if (!strcmp(r->op, "=") || !strcmp(r->op, "==")) return same(e->state, r->value);
    if (!strcmp(r->op, "!=")) return !same(e->state, r->value);
    if (!number(e->state, &a) || !number(r->value, &b)) return 0;
    if (!strcmp(r->op, "<")) return a < b;
    if (!strcmp(r->op, "<=")) return a <= b;
    if (!strcmp(r->op, ">")) return a > b;
    return a >= b;
}

static void add_active(const Entity *e, const AlertRule *r)
{
    active_total++;
    if (nactive < MAXALERT) {
        active[nactive].entity = e;
        active[nactive++].rule = r;
    }
}

/* A new condition is an inactive-to-active edge, not a count change.
 * Track every rule even if the visible active list is full. */
static void check_active(Entity *e, int index, int is_active,
                         const AlertRule *rule)
{
    unsigned char mask = (unsigned char)(1u << (index % 8));
    unsigned char *flags = &e->alert_flags[index / 8];

    if (is_active) {
        if (!(*flags & mask)) unread = 1;
        *flags |= mask;
        add_active(e, rule);
    } else {
        *flags &= (unsigned char)~mask;
    }
}

void alert_refresh(void)
{
    int i, j, visible;
    double v;
    Entity *e;
    if (!changed) return;
    changed = 0;
    nactive = 0;
    active_total = 0;
    for (i = 0; i < nent; i++) {
        e = ents[i];
        visible = model_visible(e);
        check_active(e, MAXALERTRULE,
                     visible && model_battery(e, &v) && v <= battery_low, NULL);
        for (j = 0; j < nrules; j++)
            if (!rules[j]->transition)
                check_active(e, j, visible && condition(e, rules[j]), rules[j]);
    }
}

static void event_add(const Entity *e, const AlertRule *r)
{
    Event *event;
    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    event = malloc(sizeof(*event));
    if (!event) return;
    copystr(event->key, sizeof(event->key), e->key);
    copystr(event->message, sizeof(event->message), r->message);
    if (!tm || !strftime(event->stamp, sizeof(event->stamp), "%H:%M", tm))
        copystr(event->stamp, sizeof(event->stamp), "--:--");
    if (nevents == MAXALERT) free(events[--nevents]);
    memmove(events + 1, events, (size_t)nevents * sizeof(events[0]));
    events[0] = event;
    nevents++;
    unread = 1;
}

void alert_transition(const Entity *e, const char *value, int retained)
{
    int i;
    if (retained || !e->alert_baseline || !e->seen || same(e->state, value) ||
        !model_visible(e)) return;
    for (i = 0; i < nrules; i++)
        if (rules[i]->transition && same(e->state, rules[i]->op) &&
            same(value, rules[i]->value) && matches(e, rules[i])) event_add(e, rules[i]);
}

int alert_unread(void) { return unread; }
void alert_mark_seen(void) { unread = 0; }

unsigned long alert_active_count(void) { return active_total; }
int alert_event_count(void) { return nevents; }
int alert_rows(void) { return nactive + nevents; }

/* Return 1 for active condition, 2 for event, 0 for invalid index. */
int alert_row(int index, char *label, size_t cap, char *detail, size_t dcap)
{
    char b[KEYLEN + VAL * 2 + 32];
    const Entity *e;
    const AlertRule *r;
    const Event *ev;
    if (index < 0 || index >= alert_rows()) return 0;
    if (index < nactive) {
        e = active[index].entity; r = active[index].rule;
        sprintf(b, "WARN  %s: %s (%s%s)", r ? r->message : "Low battery",
                model_name(e), e->state, r ? "" : "%");
        copystr(label, cap, b);
        copystr(detail, dcap, e->key);
        return 1;
    }
    ev = events[index - nactive];
    sprintf(b, "%s INFO  %s", ev->stamp, ev->message);
    copystr(label, cap, b);
    copystr(detail, dcap, ev->key);
    return 2;
}

void alert_ack(int index)
{
    index -= nactive;
    if (index < 0 || index >= nevents) return;
    free(events[index]);
    nevents--;
    memmove(events + index, events + index + 1,
            (size_t)(nevents - index) * sizeof(events[0]));
}
