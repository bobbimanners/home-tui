#include "home.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void check(Entity *e, int k, const char *t, const char *p)
{
    char topic[320], payload[VAL];
    assert(model_command(e, k, topic, sizeof(topic), payload, sizeof(payload)));
    assert(!strcmp(topic, t));
    assert(!strcmp(payload, p));
}

int main(void)
{
    char t[320], p[VAL];
    Level l;
    /* Invalidations follow changes to stored values, not packet arrival. */
    assert(model_take_changes() == 0);
    model_message("house/number/test/state", "1");
    assert(model_take_changes() == (MODEL_LIST | MODEL_DISPLAY));
    model_message("house/number/test/state", "1");
    assert(model_take_changes() == 0);
    model_message("house/number/test/state", "2");
    assert(model_take_changes() == MODEL_DISPLAY);
    model_message("house/number/test/friendly_name", "\"Test\"");
    assert(model_take_changes() == (MODEL_LIST | MODEL_DISPLAY));
    model_message("house/number/test/friendly_name", "Test");
    assert(model_take_changes() == 0);
    model_message("house/number/test/min", "0");
    assert(model_take_changes() == MODEL_DISPLAY);
    model_message("house/number/test/min", "0.0");
    assert(model_take_changes() == 0);
    model_message("house/number/test/min", "null");
    assert(model_take_changes() == MODEL_DISPLAY);
    model_message("house/number/test/min", "null");
    assert(model_take_changes() == 0);
    model_message("house/number/test/state", "");
    assert(model_take_changes() == (MODEL_LIST | MODEL_DISPLAY));
    model_message("house/number/test/state", "2");
    assert(model_take_changes() == (MODEL_LIST | MODEL_DISPLAY));
    model_clear();
    assert(model_take_changes() == (MODEL_LIST | MODEL_DISPLAY));
    model_message("house/light/kitchen/friendly_name", "\"Kitchen\"");
    assert(nent == 1 && !model_visible(ents[0]));
    model_message("house/light/kitchen/state", "off");
    model_message("house/light/kitchen/supported_color_modes", "[\"brightness\"]");
    assert(!strcmp(ents[0]->name, "Kitchen"));
    check(ents[0], ' ', "control/light/kitchen/set", "on");
    check(ents[0], '+', "control/light/kitchen/brightness", "26");
    model_message("house/light/kitchen/state", "on");
    model_message("house/light/kitchen/brightness", "250");
    check(ents[0], '+', "control/light/kitchen/brightness", "255");
    model_message("house/climate/nest_thermostat/state", "heat");
    model_message("house/climate/nest_thermostat/temperature", "22.5");
    check(ents[1], '+', "control/climate/nest_thermostat/temperature", "23");
    check(ents[1], '-', "control/climate/nest_thermostat/temperature", "22");
    model_message("house/climate/nest_thermostat/temperature", "22");
    check(ents[1], '+', "control/climate/nest_thermostat/temperature", "22.5");
    check(ents[1], '-', "control/climate/nest_thermostat/temperature", "21.5");
    model_message("house/select/washer/state", "normal");
    check(ents[2], '-', "control/select/washer/set", "previous");
    model_message("house/number/delay/state", "0");
    check(ents[3], '+', "control/number/delay/set", "increase");
    model_message("house/lock/front/state", "locked");
    check(ents[4], 'o', "control/lock/front/set", "unlock");
    model_message("house/lock/front/state", "unavailable");
    assert(!model_command(ents[4], 'o', t, sizeof(t), p, sizeof(p)));
    assert(model_level(ents[0], &l) && l.value == 250 && l.max == 255);
    assert(model_level_command(ents[0], 0, t, sizeof(t), p, sizeof(p)));
    assert(!strcmp(t, "control/light/kitchen/set") && !strcmp(p, "off"));
    assert(model_level_command(ents[0], 128, t, sizeof(t), p, sizeof(p)));
    assert(!strcmp(t, "control/light/kitchen/brightness") && !strcmp(p, "128"));
    assert(!model_level_command(ents[0], 256, t, sizeof(t), p, sizeof(p)));
    assert(!model_level_command(ents[0], 1.5, t, sizeof(t), p, sizeof(p)));
    model_message("house/light/kitchen/state", "off");
    assert(model_level(ents[0], &l) && l.value == 0);
    assert(model_level(ents[1], &l) && l.min == 15 && l.max == 26 && l.step == 0.5);
    model_message("house/climate/nest_thermostat/min_temp", "17.5");
    model_message("house/climate/nest_thermostat/max_temp", "24.5");
    assert(model_level(ents[1], &l) && l.min == 17.5 && l.max == 24.5);
    assert(!model_level_command(ents[1], 25, t, sizeof(t), p, sizeof(p)));
    assert(model_level_command(ents[1], 23, t, sizeof(t), p, sizeof(p)));
    assert(!strcmp(p, "23"));
    assert(model_level_command(ents[1], 22.5, t, sizeof(t), p, sizeof(p)));
    assert(!strcmp(t, "control/climate/nest_thermostat/temperature") && !strcmp(p, "22.5"));
    assert(!model_level_command(ents[1], 22.25, t, sizeof(t), p, sizeof(p)));
    assert(model_level_command(ents[1], 17.5, t, sizeof(t), p, sizeof(p)));
    assert(model_level_command(ents[1], 24.5, t, sizeof(t), p, sizeof(p)));
    model_message("house/climate/nest_thermostat/temperature", "24.5");
    assert(!model_command(ents[1], '+', t, sizeof(t), p, sizeof(p)));
    model_message("house/climate/nest_thermostat/temperature", "17.5");
    assert(!model_command(ents[1], '-', t, sizeof(t), p, sizeof(p)));
    model_message("house/climate/nest_thermostat/temperature", "22");
    model_message("house/climate/nest_thermostat/min_temp", "17.6");
    model_message("house/climate/nest_thermostat/max_temp", "24.4");
    assert(model_level(ents[1], &l) && l.min == 18 && l.max == 24);
    assert(!model_level(ents[3], &l));
    model_message("house/number/delay/min", "0");
    model_message("house/number/delay/max", "24");
    model_message("house/number/delay/step", "0.5");
    assert(model_level(ents[3], &l) && l.kind == LEVEL_RELATIVE && l.step == .5);
    assert(!model_level_command(ents[3], 12, t, sizeof(t), p, sizeof(p)));
    model_message("house/number/delay/max", "unknown");
    assert(!model_level(ents[3], &l));
    hidden_toggle(ents[0]);
    assert(ents[0]->hidden);
    hidden_toggle(ents[0]);
    assert(!ents[0]->hidden);
    model_clear();
    /* Off lights can report null brightness even when dimmable. */
    model_message("house/light/collar/state", "off");
    model_message("house/light/collar/supported_color_modes", "[\"rgb\"]");
    model_message("house/light/collar/brightness", "null");
    assert(model_level(ents[0], &l) && l.value == 0);
    check(ents[0], '+', "control/light/collar/brightness", "26");
    assert(model_level_command(ents[0], 128, t, sizeof(t), p, sizeof(p)));
    model_message("house/light/collar/state", "on");
    assert(!model_level(ents[0], &l));
    assert(!model_command(ents[0], '+', t, sizeof(t), p, sizeof(p)));
    check(ents[0], ' ', "control/light/collar/set", "off");
    model_message("house/light/collar/brightness", "128");
    assert(model_level(ents[0], &l) && l.value == 128);
    model_message("house/light/collar/state", "off");
    model_message("house/light/collar/brightness", "null");
    assert(model_level(ents[0], &l) && l.value == 0);
    model_message("house/light/collar/supported_color_modes", "[\"onoff\"]");
    assert(!model_level(ents[0], &l));
    model_clear();
    cfg.strip[0] = malloc(sizeof("DA_WM_TP1_21_COMMON"));
    assert(cfg.strip[0]);
    strcpy(cfg.strip[0], "DA_WM_TP1_21_COMMON");
    cfg.nstrip = 1;
    cfg.strip[1] = malloc(sizeof("common"));
    assert(cfg.strip[1]);
    strcpy(cfg.strip[1], "common");
    cfg.nstrip = 2;
    model_message("house/switch/washer_da_wm_tp1_21_common_power/state", "off");
    assert(!strcmp(model_name(ents[0]), "washer_power"));
    model_message("house/switch/washer_da_wm_tp1_21_common_power/friendly_name",
                  "Laundry Room Samsung Washer DA WM TP1 21 Common Power");
    assert(!strcmp(model_name(ents[0]), "Laundry Room Samsung Washer Power"));
    assert(!strcmp(ents[0]->name,
                   "Laundry Room Samsung Washer DA WM TP1 21 Common Power"));
    check(ents[0], ' ', "control/switch/washer_da_wm_tp1_21_common_power/set", "on");
    model_message("house/switch/washer_da_wm_tp1_21_common_power/friendly_name",
                  "common Common Washer common");
    assert(!strcmp(model_name(ents[0]), "Washer"));
    model_message("house/switch/washer_da_wm_tp1_21_common_power/friendly_name",
                  "Uncommon commoner");
    assert(!strcmp(model_name(ents[0]), "Uncommon commoner"));
    model_message("house/switch/washer_da_wm_tp1_21_common_power/friendly_name",
                  "DA-WM-TP1-21-COMMON");
    assert(!strcmp(model_name(ents[0]), "DA-WM-TP1-21-COMMON"));
    model_message("house/switch/washer_da_wm_tp1_21_common_power/friendly_name", "");
    assert(!strcmp(model_name(ents[0]), "washer_power"));
    model_clear();
    config_clear();
    cfg.strip[0] = malloc(sizeof("(Diagnostic Mode)"));
    assert(cfg.strip[0]);
    strcpy(cfg.strip[0], "(Diagnostic Mode)");
    cfg.nstrip = 1;
    model_message("house/switch/washer/state", "off");
    model_message("house/switch/washer/friendly_name",
                  "Washer (diagnostic_mode) Power (Bosch)");
    assert(!strcmp(model_name(ents[0]), "Washer Power (Bosch)"));
    model_message("house/switch/washer/friendly_name",
                  "Washer(Diagnostic Mode)Power");
    assert(!strcmp(model_name(ents[0]), "Washer Power"));
    cfg.strip[1] = malloc(sizeof("(*)"));
    assert(cfg.strip[1]);
    strcpy(cfg.strip[1], "(*)");
    cfg.nstrip = 2;
    model_message("house/switch/washer/friendly_name",
                  "(Laundry) Washer (Bosch (WiFi)) (Test) Power (Other)");
    assert(!strcmp(model_name(ents[0]), "Washer Power"));
    assert(!strcmp(ents[0]->name,
                   "(Laundry) Washer (Bosch (WiFi)) (Test) Power (Other)"));
    check(ents[0], ' ', "control/switch/washer/set", "on");
    model_message("house/switch/washer/friendly_name", "Washer (unfinished");
    assert(!strcmp(model_name(ents[0]), "Washer (unfinished"));
    model_message("house/switch/washer/friendly_name", "(Only name)");
    assert(!strcmp(model_name(ents[0]), "(Only name)"));
    model_clear();
    config_clear();
    puts("model and display-name cleanup: OK");
    return 0;
}
