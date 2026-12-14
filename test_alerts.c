#include "home.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
    char label[400], detail[256];
    double v;
    int percent, i;
    assert(alert_config("alert_state garage_door open \"Garage door open\""));
    assert(alert_config("alert_state freezer > -12 \"Freezer too warm\""));
    assert(alert_config("alert_transition washer*running on off \"Washer finished\""));
    assert(alert_config("alert_transition appliance unavailable available \"Recovered\""));
    assert(!alert_config("alert_state x > nonsense \"bad\""));
    assert(!alert_config("alert_transition x on off \"unclosed"));
    model_message("house/sensor/door_battery/state", "20");
    model_message("house/sensor/door_battery_voltage/state", "3.1");
    model_message("house/sensor/notbattery/state", "12");
    model_message("house/sensor/battery_temperature/state", "15");
    model_message("house/sensor/battery_2/state", "101");
    assert(model_battery(ents[0], &v) && v == 20);
    for (i = 1; i <= 4; i++) assert(!model_battery(ents[i], &v));
    assert(battery_colour(0) == BAD && battery_colour(20) == BAD);
    assert(battery_colour(20.1) == WARN && battery_colour(60) == WARN);
    assert((battery_colour(40) & 15) == 14); /* bright yellow, not brown */
    assert(battery_colour(60.1) == GOOD);
    model_message("house/binary_sensor/garage_door/state", "open");
    model_message("house/sensor/freezer/state", "-10");
    alert_refresh();
    assert(alert_active_count() == 3 && alert_unread());
    alert_mark_seen();
    assert(!alert_unread());
    model_message("house/sensor/door_battery/state", "19");
    alert_refresh();
    assert(!alert_unread());
    /* A different condition appearing at the same count is still new. */
    model_message("house/sensor/door_battery/state", "21");
    model_message("house/sensor/other_battery/state", "20");
    alert_refresh();
    assert(alert_active_count() == 3 && alert_unread());
    alert_mark_seen();
    model_message("house/sensor/other_battery/state", "80");
    model_message("house/sensor/door_battery/state", "20");
    alert_refresh();
    assert(alert_active_count() == 3 && alert_unread());
    alert_mark_seen();
    assert(alert_row(0, label, sizeof(label), detail, sizeof(detail)) == 1);
    assert(strstr(label, "Low battery") && strstr(label, "20%"));
    alert_ack(0); alert_ack_all();
    assert(alert_active_count() == 3);
    model_message("house/sensor/door_battery/state", "21");
    model_message("house/binary_sensor/garage_door/state", "closed");
    model_message("house/sensor/freezer/state", "-18");
    alert_refresh(); assert(!alert_active_count());
    /* Startup, retained replacement, live duplicate, reconnect baseline. */
    model_message_live("house/binary_sensor/washer_foo_running/state", "off", 0);
    assert(!alert_event_count());
    model_message_live("house/binary_sensor/washer_foo_running/state", "on", 1);
    model_message_live("house/binary_sensor/washer_foo_running/state", "off", 1);
    assert(!alert_event_count());
    model_message_live("house/binary_sensor/washer_foo_running/state", "on", 1);
    model_message_live("house/binary_sensor/washer_foo_running/state", "off", 0);
    model_message_live("house/binary_sensor/washer_foo_running/state", "off", 0);
    assert(alert_event_count() == 1 && alert_unread());
    alert_mark_seen();
    alert_reset_baselines();
    model_message_live("house/binary_sensor/washer_foo_running/state", "on", 0);
    alert_reset_baselines();
    model_message_live("house/binary_sensor/washer_foo_running/state", "off", 0);
    assert(alert_event_count() == 1 && !alert_unread());
    model_clear(); alert_refresh();
    assert(alert_event_count() == 1 && !alert_active_count());
    assert(alert_row(0, label, sizeof(label), detail, sizeof(detail)) == 2);
    assert(strstr(label, "Washer finished"));
    alert_ack(0); assert(!alert_event_count());
    for (i = 0; i < MAXALERT + 3; i++) {
        model_message_live("house/binary_sensor/washer_foo_running/state", "on", 0);
        model_message_live("house/binary_sensor/washer_foo_running/state", "off", 0);
    }
    assert(alert_event_count() == MAXALERT);
    alert_ack_all();
    model_clear();
    model_message("house/light/kitchen/state", "on");
    model_message("house/light/kitchen/supported_color_modes", "[\"brightness\"]");
    model_message("house/light/kitchen/brightness", "128");
    assert(model_brightness(ents[0], &percent) && percent == 50);
    assert(brightness_colour(percent) == WARN);
    assert(brightness_colour(0) == DIM);
    assert(brightness_colour(1) == BAD && brightness_colour(33) == BAD);
    assert(brightness_colour(34) == WARN && brightness_colour(66) == WARN);
    assert(brightness_colour(67) == WHITE && brightness_colour(100) == WHITE);
    model_message("house/light/kitchen/state", "off");
    assert(model_brightness(ents[0], &percent) && percent == 0);
    assert(alert_config("battery_low 15"));
    assert(battery_colour(16) == WARN);
    model_clear(); config_clear();
    puts("battery, brightness, alert rules, reconnect, deduplication and bounded history: OK");
    return 0;
}
