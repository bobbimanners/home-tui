#include "home.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
Config cfg;
Entity *ents[MAXENT];
int nent, overflow;
static char *hidden[MAXENT];
static int nhidden;
void copystr(char *d, size_t n, const char *s)
{
    if (n) {
        strncpy(d, s, n - 1);
        d[n - 1] = 0;
    }
}

int contains(const char *s, const char *p)
{
    const char *a, *b;
    if (!*p)
        return 1;
    for (; *s; s++) {
        a = s;
        b = p;
        while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) {
            a++;
            b++;
        }
        if (!*b)
            return 1;
    }
    return 0;
}

static void attr_string(char *d, const char *s)
{
    size_t n = strlen(s), i, j = 0;
    if (n >= 2 && s[0] == '"' && s[n - 1] == '"') {
        for (i = 1; i < n - 1 && j < VAL - 1; i++) {
            if (s[i] == '\\' && i + 1 < n - 1) {
                i++;
                if (s[i] == 'n' || s[i] == 'r' || s[i] == 't') {
                    d[j++] = ' ';
                    continue;
                }
            }
            d[j++] = s[i];
        }
        d[j] = 0;
    } else copystr(d, VAL, s);
}

static int prefix(const char *s, const char *p)
{
    return strncmp(s, p, strlen(p)) == 0;
}

static int line(FILE *f, char *s, size_t n)
{
    size_t len;
    if (!fgets(s, (int)n, f))
        return 0;
    len = strlen(s);
    if (len && s[len - 1] != '\n' && !feof(f)) {
        int c = fgetc(f);
        if (c != '\n' && c != EOF)
            return -1;
    }
    while (len && (s[len - 1] == '\n' || s[len - 1] == '\r'))
        s[--len] = 0;
    return 1;
}

/* Screen rules are allocated individually, avoiding a large DOS data segment. */
void config_clear(void)
{
    int i;
    for (i = 0; i < cfg.nscreens; i++)
        free(cfg.screens[i].rules);
    for (i = 0; i < cfg.nstrip; i++)
        free(cfg.strip[i]);
    memset(&cfg, 0, sizeof(cfg));
    alert_config_clear();
}

int config_load(const char *path, char *err, size_t cap)
{
    FILE *f;
    char b[512], *end, *p, *tail;
    long port;
    int r, i, lineno = 0;
    CustomScreen *section = NULL;
    Rule *rule, *newrules;
    char msg[160];

    config_clear();
    f = fopen(path, "r");
    if (!f) {
        copystr(err, cap, "Cannot open configuration (use -c path)");
        return 0;
    }
    /* The first four lines retain the Zapple-II wire/config convention. */
    for (i = 0; i < 4; i++) {
        lineno++;
        r = line(f, b, sizeof(b));
        if (r != 1 || strlen(b) > 255)
            goto bad;
        switch (i) {
            case 0:
                copystr(cfg.host, sizeof(cfg.host), b);
                if (!*b)
                    goto bad;
                break;
            case 1:
                port = strtol(b, &end, 10);
                if (*end || port < 1 || port > 65535)
                    goto bad;
                cfg.port = (unsigned)port;
                break;
            case 2:
                copystr(cfg.user, sizeof(cfg.user), b);
                break;
            case 3:
                copystr(cfg.pass, sizeof(cfg.pass), b);
                break;
        }
    }
    if (*cfg.pass && !*cfg.user)
        goto bad;
    while ((r = line(f, b, sizeof(b))) == 1) {
        lineno++;
        p = b;
        while (isspace((unsigned char)*p))
            p++;
        tail = p + strlen(p);
        while (tail > p && isspace((unsigned char)tail[-1]))
            *--tail = 0;
        if (!*p || *p == '#')
            continue;
        if (prefix(p, "alert_") || prefix(p, "battery_")) {
            if (section || !alert_config(p))
                goto bad;
            continue;
        }
        if (*p == '[') {
            if (tail - p < 3 || tail[-1] != ']')
                goto bad;
            *--tail = 0;
            p++;
            if (strlen(p) >= SCREEN_NAME || cfg.nscreens == MAXSCREEN)
                goto bad;
            for (i = 0; i < cfg.nscreens; i++)
                if (!strcmp(cfg.screens[i].name, p))
                    goto bad;
            section = &cfg.screens[cfg.nscreens++];
            copystr(section->name, sizeof(section->name), p);
            continue;
        }
        /* Display-name rules are global and precede named screens. */
        if (prefix(p, "strip ")) {
            p += 6;
            while (isspace((unsigned char)*p))
                p++;
            if (section || !*p || strlen(p) >= VAL || cfg.nstrip == MAXSTRIP)
                goto bad;
            /* A rule is a whole phrase or a parenthesized expression. */
            if (!(*p == '(' && p[strlen(p) - 1] == ')') &&
                    (!isalnum((unsigned char)*p) ||
                     !isalnum((unsigned char)p[strlen(p) - 1])))
                goto bad;
            end = malloc(strlen(p) + 1);
            if (!end)
                goto bad;
            strcpy(end, p);
            cfg.strip[cfg.nstrip++] = end;
            continue;
        }
        if (prefix(p, "include "))
            i = 0;
        else if (prefix(p, "exclude "))
            i = 1;
        else goto bad;
        p += 8;
        while (isspace((unsigned char)*p))
            p++;
        if (!*p || strlen(p) >= VAL)
            goto bad;
        if (section) {
            if (section->nrules == MAXRULE)
                goto bad;
            newrules = realloc(section->rules,
                    (size_t)(section->nrules + 1) * sizeof(Rule));
            if (!newrules)
                goto bad;
            section->rules = newrules;
            rule = &section->rules[section->nrules++];
        } else {
            if (cfg.nrules == MAXRULE)
                goto bad;
            rule = &cfg.rules[cfg.nrules++];
        }
        rule->exclude = i;
        copystr(rule->text, VAL, p);
    }
    if (r < 0 || ferror(f)) {
        lineno++;
        goto bad;
    }
    fclose(f);
    return 1;
bad:
    fclose(f);
    config_clear();
    sprintf(msg, "Invalid configuration at line %d (syntax, length, limit or allocation)", lineno);
    copystr(err, cap, msg);
    return 0;
}

/* Local screens never discard discovery data. Includes are ORed;
 * any matching exclusion wins. Match both keys and friendly names. */
int model_screen_match(const Entity *e, int index)
{
    const CustomScreen *section;
    const Rule *rule;
    int i, includes = 0, matched = 0, hit;
    if (index < 0 || index >= cfg.nscreens)
        return 0;
    section = &cfg.screens[index];
    for (i = 0; i < section->nrules; i++) {
        rule = &section->rules[i];
        hit = contains(e->key, rule->text) || contains(e->name, rule->text);
        if (rule->exclude && hit)
            return 0;
        if (!rule->exclude) {
            includes = 1;
            if (hit)
                matched = 1;
        }
    }
    return !includes || matched;
}

static int hid_index(const char *s)
{
    int i;
    for (i = 0; i < nhidden; i++)
        if (!strcmp(s, hidden[i]))
            return i;
    return -1;
}

static int hid_add(const char *s)
{
    char *p;
    if (nhidden >= MAXENT)
        return 0;
    p = malloc(strlen(s) + 1);
    if (!p)
        return 0;
    strcpy(p, s);
    hidden[nhidden++] = p;
    return 1;
}

void hidden_load(const char *path)
{
    FILE *f;
    char b[KEYLEN + 3];
    int r;
    f = fopen(path, "r");
    if (!f)
        return;
    while ((r = line(f, b, sizeof(b))) == 1) {
        if (*b && hid_index(b) < 0)
            hid_add(b);
    }
    fclose(f);
}

/* DOS rename() cannot replace an existing file. Keep a backup until the
 * new list is installed; use valid 8.3 scratch names in the same directory. */
#ifdef HOME_DOS
static int exists_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    fclose(f);
    return 1;
}
#endif

int hidden_save(const char *path)
{
    FILE *f;
    char tmp[512];
    int i, ok = 1;
#ifdef HOME_DOS
    char backup[512];
    const char *base = path, *p;
    size_t dirlen;
    int had_old;
    for (p = path; *p; p++)
        if (*p == '/' || *p == '\\' || *p == ':')
            base = p + 1;
    dirlen = (size_t)(base - path);
    if (dirlen + sizeof("HOMESAVE.$$$") > sizeof(tmp) ||
        contains(base, "HOMESAVE.$$$") || contains(base, "HOMESAVE.BAK"))
        return 0;
    memcpy(tmp, path, dirlen);
    strcpy(tmp + dirlen, "HOMESAVE.$$$");
    memcpy(backup, path, dirlen);
    strcpy(backup + dirlen, "HOMESAVE.BAK");
    /* Never overwrite a leftover backup (e.g. after a power failure). */
    if (exists_file(tmp) || exists_file(backup))
        return 0;
#else
    if (strlen(path) + 5 >= sizeof(tmp))
        return 0;
    strcpy(tmp, path);
    strcat(tmp, ".tmp");
#endif
    f = fopen(tmp, "w");
    if (!f)
        return 0;
    for (i = 0; i < nhidden; i++)
        if (fprintf(f, "%s\n", hidden[i]) < 0)
            ok = 0;
    if (fclose(f))
        ok = 0;
    if (!ok) {
        remove(tmp);
        return 0;
    }
#ifdef HOME_DOS
    had_old = exists_file(path);
    if (had_old && rename(path, backup)) {
        remove(tmp);
        return 0;
    }
    if (rename(tmp, path)) {
        if (had_old)
            rename(backup, path);
        remove(tmp);
        return 0;
    }
    if (had_old)
        remove(backup);
#else
    if (rename(tmp, path)) {
        remove(tmp);
        return 0;
    }
#endif
    return 1;
}

int hidden_toggle(Entity *e)
{
    int i = hid_index(e->key);
    if (i >= 0) {
        free(hidden[i]);
        hidden[i] = hidden[--nhidden];
        e->hidden = 0;
    } else if (hid_add(e->key))
        e->hidden = 1;
    else return 0;
    return 1;
}

void model_clear(void)
{
    int i;
    for (i = 0; i < nent; i++) {
        free(ents[i]->display_name);
        free(ents[i]);
    }
    nent = overflow = 0;
    alert_changed();
}

static int key_allowed(const char *key)
{
    int i, inc = 0, match = 0;
    for (i = 0; i < cfg.nrules; i++) {
        if (cfg.rules[i].exclude) {
            if (contains(key, cfg.rules[i].text))
                return 0;
        } else {
            inc = 1;
            if (contains(key, cfg.rules[i].text))
                match = 1;
        }
    }
    return !inc || match;
}

int model_visible(const Entity *e)
{
    int i;
    if (!e->seen)
        return 0;
    for (i = 0; i < cfg.nrules; i++)
        if (cfg.rules[i].exclude && contains(e->name, cfg.rules[i].text))
            return 0;
    return 1;
}

/* Keep the MQTT identity and original friendly name intact. Only the
 * presentation label is cleaned, and only when the source name changes. */
static const char *raw_name(const Entity *e)
{
    const char *p;

    if (*e->name)
        return e->name;
    p = strchr(e->key, '/');
    return p ? p + 1 : e->key;
}

const char *model_name(const Entity *e)
{
    return e->display_name ? e->display_name : raw_name(e);
}

/* Treat underscores, whitespace and hyphens as equivalent word separators. */
static int separator(char c)
{
    return c == '_' || c == '-' || isspace((unsigned char)c);
}

/* Return the end of a case-insensitive matching phrase, or NULL. */
static char *match_end(char *s, const char *rule)
{
    while (*rule) {
        if (separator(*rule)) {
            if (!separator(*s))
                return NULL;
            while (separator(*rule))
                rule++;
            while (separator(*s))
                s++;
        } else {
            if (!*s || tolower((unsigned char)*s) !=
                       tolower((unsigned char)*rule))
                return NULL;
            s++;
            rule++;
        }
    }
    return s;
}

static char *phrase_end(char *s, const char *rule)
{
    char *end = match_end(s, rule);

    return end && !isalnum((unsigned char)*end) ? end : NULL;
}

/* Match a complete balanced parenthesized group. A literal rule uses the
 * same case and separator matching as ordinary phrases; (*) matches any
 * complete group, including nested parentheses. */
static char *group_end(char *s, const char *rule)
{
    char *p;
    int depth = 0;

    if (*s != '(')
        return NULL;
    for (p = s; *p; p++) {
        if (*p == '(')
            depth++;
        else if (*p == ')' && --depth == 0) {
            p++;
            if (!strcmp(rule, "(*)") || match_end(s, rule) == p)
                return p;
            return NULL;
        }
    }
    return NULL;
}

static void update_display_name(Entity *e)
{
    char label[KEYLEN + 1];
    char *p, *end, *start, *after;
    const char *original = raw_name(e);
    int i, group;

    free(e->display_name);
    e->display_name = NULL;
    if (!cfg.nstrip)
        return;
    strcpy(label, original); /* Both source fields fit in KEYLEN + 1. */

    for (i = 0; i < cfg.nstrip; i++) {
        p = label;
        group = cfg.strip[i][0] == '(';
        while (*p) {
            if (!group && p != label && isalnum((unsigned char)p[-1])) {
                p++;
                continue;
            }
            end = group ? group_end(p, cfg.strip[i]) :
                          phrase_end(p, cfg.strip[i]);
            if (!end) {
                p++;
                continue;
            }

            /* Remove the phrase and redundant adjacent separators, retaining
             * the original separator between surviving words. */
            start = p;
            after = end;
            while (start > label && separator(start[-1]))
                start--;
            while (separator(*after))
                after++;
            if (!*after || start == label)
                p = start;
            else if (start == p)
                after = end;
            /* Do not join two words separated only by a removed group. */
            if (group && p > label && isalnum((unsigned char)p[-1]) &&
                    isalnum((unsigned char)*after))
                *p++ = ' ';
            memmove(p, after, strlen(after) + 1);
            /* Revisit the new boundary to handle consecutive matches. */
            p = start;
        }
    }

    /* Never leave an entity with a blank label. */
    if (*label && strcmp(label, original)) {
        e->display_name = malloc(strlen(label) + 1);
        if (e->display_name)
            strcpy(e->display_name, label);
    }
}

static int numeric(const char *s, double *v);

static int valid_brightness(const char *s, double *v)
{
    return numeric(s, v) && *v >= 0 && *v <= 255;
}

void model_message(const char *topic, const char *value)
{
    model_message_live(topic, value, 1);
}

void model_message_live(const char *topic, const char *value, int retained)
{
    const char *a, *b, *c;
    char key[KEYLEN + 1];
    size_t n;
    Entity *e;
    int i, range_attr = 0;
    double value_num;
    if (!prefix(topic, "house/"))
        return;
    a = topic + 6;
    b = strchr(a, '/');
    if (!b || b == a)
        return;
    c = strchr(b + 1, '/');
    if (!c || c == b + 1 || strchr(c + 1, '/'))
        return;
    n = (size_t)(c - a);
    if (n > KEYLEN)
        return;
    memcpy(key, a, n);
    key[n] = 0;
    c++;
    if (!key_allowed(key))
        return;
    if ((prefix(key, "number/") && !strcmp(c, "min")) ||
        (prefix(key, "climate/") && !strcmp(c, "min_temp")))
        range_attr = 1;
    else if ((prefix(key, "number/") && !strcmp(c, "max")) ||
             (prefix(key, "climate/") && !strcmp(c, "max_temp")))
        range_attr = 2;
    else if (prefix(key, "number/") && !strcmp(c, "step"))
        range_attr = 4;
    if (!range_attr && strcmp(c, "state") && strcmp(c, "friendly_name") && strcmp(c, "temperature") && strcmp(c, "current_temperature") && strcmp(c, "brightness") && strcmp(c, "supported_color_modes"))
        return;
    for (i = 0; i < nent; i++)
        if (!strcmp(key, ents[i]->key))
            break;
    if (i == nent) {
        if (nent == MAXENT) {
            overflow = 1;
            return;
        }
        e = calloc(1, sizeof(*e));
        if (!e) {
            overflow = 1;
            return;
        }
        strcpy(e->key, key);
        e->hidden = hid_index(key) >= 0;
        ents[nent++] = e;
        update_display_name(e);
    } else e = ents[i];
    if (range_attr) {
        e->range_flags &= ~(unsigned)range_attr;
        if (numeric(value, &value_num) && (range_attr != 4 || value_num > 0)) {
            e->range_flags |= (unsigned)range_attr;
            if (range_attr == 1) e->minimum = value_num;
            else if (range_attr == 2) e->maximum = value_num;
            else e->increment = value_num;
        }
    } else if (!strcmp(c, "state")) {
        alert_transition(e, value, retained);
        copystr(e->state, VAL, value);
        if (prefix(e->key, "light/") && !strcmp(value, "on") &&
            !valid_brightness(e->now, &value_num))
            e->brightness_known = 0;
        e->seen = *value != 0;
        e->alert_baseline = e->seen;
        alert_changed();
    } else if (!strcmp(c, "friendly_name")) {
        attr_string(e->name, value);
        update_display_name(e);
        alert_changed();
    } else if (!strcmp(c, "brightness") && prefix(key, "light/")) {
        copystr(e->now, VAL, value);
        if (valid_brightness(value, &value_num))
            e->brightness_known = 1;
        else if (!strcmp(e->state, "on"))
            e->brightness_known = 0;
    } else if (!strcmp(c, "current_temperature") || (!strcmp(c, "temperature") && prefix(key, "weather/")))
        copystr(e->now, VAL, value);
    else if (!strcmp(c, "temperature"))
        copystr(e->target, VAL, value);
    else copystr(e->modes, VAL, value);
}

/* Match complete HA colour-mode tokens, not substrings such as rgb_unknown.
 * Handles JSON arrays, Python-style lists and plain token strings. */
static int brightness_mode(const char *s)
{
    static const char *modes[] = { "brightness", "color_temp", "hs", "xy",
                                   "rgb", "rgbw", "rgbww", "white" };
    const char *start;
    size_t n;
    unsigned i;
    int found = 0;
    while (*s) {
        while (*s && !isalnum((unsigned char)*s) && *s != '_') s++;
        start = s;
        while (isalnum((unsigned char)*s) || *s == '_') s++;
        n = (size_t)(s - start);
        if (n == 5 && !strncmp(start, "onoff", n)) return 0;
        for (i = 0; i < sizeof(modes) / sizeof(modes[0]); i++)
            if (strlen(modes[i]) == n && !strncmp(start, modes[i], n))
                found = 1;
    }
    return found;
}

/* An off light has no current brightness by definition. Do not infer
 * dimming from the artificial 0% alone: require real brightness telemetry
 * plus a supported colour mode. An on light needs a valid current value. */
static int dimmable(const Entity *e)
{
    double value;
    if (!prefix(e->key, "light/") || !brightness_mode(e->modes) ||
        !e->brightness_known)
        return 0;
    if (!strcmp(e->state, "off")) return 1;
    return !strcmp(e->state, "on") && valid_brightness(e->now, &value);
}

int model_control(const Entity *e)
{
    return prefix(e->key, "light/") || prefix(e->key, "switch/") || prefix(e->key, "lock/") || prefix(e->key, "select/") || prefix(e->key, "number/") || !strcmp(e->key, "climate/nest_thermostat");
}

const char *model_action(const Entity *e)
{
    if (prefix(e->key, "lock/"))
        return "LOCK";
    if (prefix(e->key, "select/"))
        return "SELECT";
    if (prefix(e->key, "number/"))
        return "NUMBER";
    if (!strcmp(e->key, "climate/nest_thermostat"))
        return "TEMP";
    if (dimmable(e))
        return "DIM";
    if (model_control(e))
        return "TOGGLE";
    return "";
}

static int numeric(const char *s, double * v)
{
    char *end;
    *v = strtod(s, &end);
    return end != s && !*end && *v >= -1000000.0 && *v <= 1000000.0;
}

/* Battery detection uses original labels, never stripped display names. */
static int word(const char *s, const char *token)
{
    const char *p;
    size_t i, n = strlen(token);
    for (p = s; *p; p++) {
        if (p != s && isalnum((unsigned char)p[-1])) continue;
        for (i = 0; i < n && p[i] &&
             tolower((unsigned char)p[i]) == (unsigned char)token[i]; i++) {}
        if (i == n && !isalnum((unsigned char)p[i])) return 1;
    }
    return 0;
}

int model_battery(const Entity *e, double *value)
{
    static const char *excluded[] = {"voltage", "temperature", "charging",
        "charger", "current", "power", "health", "cycles", "capacity",
        "runtime", "time", "energy", "status"};
    unsigned i;
    if (!e || !e->seen || !prefix(e->key, "sensor/") ||
        (!word(e->key, "battery") && !word(e->name, "battery")) ||
        !numeric(e->state, value) || *value < 0 || *value > 100) return 0;
    for (i = 0; i < sizeof(excluded) / sizeof(excluded[0]); i++)
        if (word(e->key, excluded[i]) || word(e->name, excluded[i])) return 0;
    return 1;
}

int model_brightness(const Entity *e, int *percent)
{
    Level l;
    if (!e || !dimmable(e) || !model_level(e, &l)) return 0;
    *percent = (int)(l.value * 100 / 255 + .5);
    return 1;
}

unsigned char brightness_colour(int percent)
{
    if (!percent) return DIM;
    if (percent <= 33) return BAD;
    if (percent <= 66) return WARN;
    return WHITE;
}

/* Absolute control is limited to the existing bridge's command contract.
 * Number entities have relative commands only, even with advertised bounds. */
int model_level(const Entity *e, Level *l)
{
    if (!e || !e->seen || !*e->state || !strcmp(e->state, "unknown") ||
        !strcmp(e->state, "unavailable"))
        return 0;
    l->kind = LEVEL_ABSOLUTE;
    if (dimmable(e)) {
        l->min = 0;
        l->max = 255;
        l->step = 1;
        if (!strcmp(e->state, "off")) l->value = 0;
        else if (strcmp(e->state, "on") || !numeric(e->now, &l->value))
            return 0;
    } else if (!strcmp(e->key, "climate/nest_thermostat")) {
        if (!numeric(e->target, &l->value)) return 0;
        /* Nest accepts half-degree setpoints within the client range. */
        l->min = 15;
        l->max = 26;
        l->step = 0.5;
        if ((e->range_flags & 1) && e->minimum > l->min) {
            l->min = e->minimum;
            if (l->min <= 26 && l->min * 2 != (int)(l->min * 2))
                l->min = ((int)(l->min * 2) + 1) / 2.0;
        }
        if ((e->range_flags & 2) && e->maximum < l->max) {
            l->max = e->maximum;
            if (l->max >= 15) l->max = (int)(l->max * 2) / 2.0;
        }
    } else if (prefix(e->key, "number/") && (e->range_flags & 3) == 3 &&
               numeric(e->state, &l->value)) {
        l->kind = LEVEL_RELATIVE;
        l->min = e->minimum;
        l->max = e->maximum;
        l->step = e->range_flags & 4 ? e->increment : 0;
    } else return 0;
    return l->max > l->min && l->value >= l->min && l->value <= l->max;
}

int model_level_command(const Entity *e, double value, char *topic, size_t cap,
                        char *payload, size_t pcap)
{
    Level l;
    const char *suffix;
    char b[40];
    if (!model_level(e, &l) || l.kind != LEVEL_ABSOLUTE ||
        !(value >= l.min && value <= l.max) ||
        value / l.step != (int)(value / l.step))
        return 0;
    if (dimmable(e) && value == 0) {
        suffix = "/set";
        strcpy(b, "off");
    } else {
        suffix = dimmable(e) ? "/brightness" : "/temperature";
        if (value == (int)value)
            sprintf(b, "%d", (int)value);
        else
            sprintf(b, "%d.5", (int)value);
    }
    if (strlen(e->key) + strlen(suffix) + 9 > cap || strlen(b) >= pcap)
        return 0;
    strcpy(topic, "control/");
    strcat(topic, e->key);
    strcat(topic, suffix);
    strcpy(payload, b);
    return 1;
}

int model_command(const Entity *e, int key, char *topic, size_t cap, char *payload, size_t pcap)
{
    const char *suf = "/set", *p = NULL;
    double v;
    int step = key == '+' ? 1 : -1;
    char b[40];
    if (!e || !e->seen || !*e->state || !strcmp(e->state, "unknown") || !strcmp(e->state, "unavailable"))
        return 0;
    if (key == ' ' && (prefix(e->key, "light/") || prefix(e->key, "switch/"))) {
        if (!strcmp(e->state, "on"))
            p = "off";
        else if (!strcmp(e->state, "off"))
            p = "on";
    } else if (prefix(e->key, "lock/")) {
        if (key == 'l' && !strcmp(e->state, "unlocked"))
            p = "lock";
        if (key == 'o' && !strcmp(e->state, "locked"))
            p = "unlock";
    } else if (key == '+' || key == '-') {
        if (prefix(e->key, "select/"))
            p = step > 0 ? "next" : "previous";
        else if (prefix(e->key, "number/"))
            p = step > 0 ? "increase" : "decrease";
        else if (!strcmp(e->key, "climate/nest_thermostat") && numeric(e->target, &v)) {
            if (v < 15 || v > 26) return 0;
            /* Advance to the next half-degree grid point. */
            if (step > 0)
                v = ((int)(v * 2) + 1) / 2.0;
            else {
                double ticks = v * 2;
                int whole = (int)ticks;
                v = (whole - (ticks == whole ? 1 : 0)) / 2.0;
            }
            return model_level_command(e, v, topic, cap, payload, pcap);
        } else if (dimmable(e) && !strcmp(e->state, "off") && step > 0) {
            suf = "/brightness";
            p = "26";
        } else if (dimmable(e) && !strcmp(e->state, "on") && numeric(e->now, &v)) {
            v += step * 26;
            if (v < 1)
                v = 1;
            if (v > 255)
                v = 255;
            suf = "/brightness";
            sprintf(b, "%d", (int)v);
            p = b;
        }
    }
    if (!p || strlen(e->key) + strlen(suf) + 9 > cap || strlen(p) >= pcap)
        return 0;
    strcpy(topic, "control/");
    strcat(topic, e->key);
    strcat(topic, suf);
    strcpy(payload, p);
    return 1;
}
