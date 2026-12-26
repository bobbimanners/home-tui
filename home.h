#ifndef HOME_H
#define HOME_H
#include <stddef.h>
#define KEYLEN 255
#define VAL 160
#ifndef MAXENT
#define MAXENT 2048
#endif
#ifndef MAXRULE
#define MAXRULE 64
#endif
#ifndef MAXSCREEN
#define MAXSCREEN 16
#endif
#ifndef MAXSTRIP
#define MAXSTRIP 64
#endif
#define SCREEN_NAME 48
#define K_UP 256
#define K_DOWN 257
#define K_LEFT 258
#define K_RIGHT 259
#define K_PGUP 260
#define K_PGDN 261
#define K_F10 262
#define K_HOME 263
#define K_END 264
#define K_BACK 265
#define K_F1 266
#define K_F2 267
#define K_F3 268
#define K_F4 269
#define K_F5 270
#define K_F6 271
#define K_F7 272
#define K_F8 273
#define K_F9 274
#define K_MOUSE 275
#define M_PRESS 1
#define M_RELEASE 2
#define M_DRAG 3
#define M_WHEEL 4
typedef struct {
    int x, y;             /* Zero-based character cells */
    int button, event, modifiers;
} MouseEvent;
extern MouseEvent mouse;
extern int mouse_enabled;
/* PC text attributes, CP437 glyphs. Bit 7 denotes bright background
 * (not blink); backends render it without changing the hardware palette. */
#define BLUE 0x1f
#define CYAN 0x1b
#define WHITE 0x1f
#define DIM 0x17
#define SEL 0x3f
#define BAR 0x30
#define WARN 0x1e
#define GOOD 0x1a
#define BAD 0x1c
#define BORDER 0x13
#define ACTIVE_BORDER 0x1f
#define INACTIVE_SEL 0x70
#define NORMAL 0x17
#define DIALOG 0x70
#define CUSTOM 0x1e
#define CUSTOM_SEL 0x3e
#define MAXALERTRULE 64
#define MAXALERT 128
#define LEVEL_ABSOLUTE 1
#define LEVEL_RELATIVE 2

typedef struct {
    unsigned char ch, attr;
}
Cell;
typedef struct {
    int exclude;
    char text[VAL];
}
Rule;
typedef struct {
    char name[SCREEN_NAME];
    Rule *rules;
    int nrules;
}
CustomScreen;
typedef struct {
    char host[256], user[256], pass[256];
    unsigned port;
    Rule rules[MAXRULE];
    int nrules;
    CustomScreen screens[MAXSCREEN];
    int nscreens;
    char *strip[MAXSTRIP];
    int nstrip;
}
Config;
typedef struct {
    char key[KEYLEN + 1], name[VAL], state[VAL], now[VAL], target[VAL], modes[VAL];
    int hidden, seen, alert_baseline;
    /* One bit per active rule, plus the automatic battery condition. */
    unsigned char alert_flags[(MAXALERTRULE + 8) / 8];
    unsigned range_flags;
    double minimum, maximum, increment;
    char *display_name;
}
Entity;
typedef struct {
    double value, min, max, step;
    int kind;
} Level;
extern Config cfg;
extern Entity *ents[MAXENT];
extern int nent, overflow;
extern Cell *screen;
extern int cols, rows;
void copystr(char *, size_t, const char *);
int contains(const char *, const char *);
int config_load(const char *, char *, size_t);
void config_clear(void);
int model_screen_match(const Entity *, int);
void hidden_load(const char *);
int hidden_save(const char *);
int hidden_toggle(Entity *);
/* Coalesced invalidation flags; reading them consumes pending changes. */
#define MODEL_DISPLAY 1u
#define MODEL_LIST 2u
unsigned model_take_changes(void);
void model_clear(void);
void model_message(const char *, const char *);
void model_message_live(const char *, const char *, int);
int model_battery(const Entity *, double *);
int model_brightness(const Entity *, int *);
unsigned char battery_colour(double);
unsigned char brightness_colour(int);
/* Alerts: presentation-independent, bounded event history. */
int alert_config(const char *);
void alert_config_clear(void);
void alert_changed(void);
void alert_transition(const Entity *, const char *, int);
void alert_reset_baselines(void);
void alert_refresh(void);
int alert_unread(void);
void alert_mark_seen(void);
unsigned long alert_active_count(void);
int alert_event_count(void);
int alert_rows(void);
int alert_row(int, char *, size_t, char *, size_t);
void alert_ack(int);
void alert_ack_all(void);
int model_visible(const Entity *);
const char *model_name(const Entity *);
int model_control(const Entity *);
const char *model_action(const Entity *);
int model_command(const Entity *, int, char *, size_t, char *, size_t);
int model_level(const Entity *, Level *);
int model_level_command(const Entity *, double, char *, size_t, char *, size_t);
/* Platform interface: return -1 error, 0 timeout, >0 bytes/key. */
int net_open(const char *, unsigned);
int net_read(unsigned char *, unsigned, int);
int net_write(const unsigned char *, unsigned);
unsigned long net_seconds(void);
void net_close(void);
const char *platform_config_path(void);
int term_charset(const char *);
/* auto, utf8, vt100, ascii */
int term_open(void);
int term_size(void);
void term_close(void);
int term_key(int);
/* Forget any cached terminal contents before the next draw. */
void term_invalidate(void);
void term_draw(void);
/* Update one ASCII cell in the current framebuffer and backend shadow. */
void term_draw_cell(int, int);
int term_quit(void);
/* MQTT session. */
int mqtt_open(void);
/* Number of complete PUBLISH messages delivered, or -1 on failure. */
int mqtt_poll(void);
int mqtt_publish(const char *, const char *);
void mqtt_close(void);
extern int mqtt_ready;
extern const char *mqtt_error;
#endif
