#include "home.h"
#include <string.h>
#include <stdio.h>
/* MQTT 3.1.1, QoS 0, clean session. Incremental RX, oversize packets drained. */
#define RXMAX 4096
static unsigned char body[RXMAX], header, rx[1024];
static unsigned long remain, mult, have, last_tx, last_ping, started;
static int phase, digits, stage, ping;
int mqtt_ready;
const char *mqtt_error = "Not connected";
static const char *topics[] = {
    "house/+/+/state", "house/+/+/friendly_name", "house/climate/+/current_temperature", "house/climate/+/temperature", "house/weather/+/temperature", "house/light/+/brightness", "house/light/+/supported_color_modes",
    "house/number/+/min", "house/number/+/max", "house/number/+/step",
    "house/climate/+/min_temp", "house/climate/+/max_temp"
};
#define REQUIRED_TOPICS 7
#define TOPIC_COUNT (sizeof(topics) / sizeof(topics[0]))
static int fail(const char *msg)
{
    mqtt_error = msg;
    mqtt_ready = stage = 0;
    net_close();
    return -1;
}

static int packet(unsigned char type, const unsigned char *p, unsigned len)
{
    unsigned char h[5];
    unsigned n = 1;
    unsigned long x = len;
    h[0] = type;
    do {
        h[n] = (unsigned char)(x % 128);
        x /= 128;
        if (x)
            h[n] |= 128;
        n++;
    } while (x);
    if (net_write(h, n) < 0 || (len && net_write(p, len) < 0))
        return fail("Network write failed");
    last_tx = net_seconds();
    return 0;
}

static unsigned putstr(unsigned char *p, const char *s)
{
    unsigned n = (unsigned)strlen(s);
    p[0] = (unsigned char)(n >> 8);
    p[1] = (unsigned char)n;
    memcpy(p + 2, s, n);
    return n + 2;
}

int mqtt_open(void)
{
    unsigned char b[800];
    unsigned n;
    static const unsigned char base[] = {
        0, 4, 'M', 'Q', 'T', 'T', 4, 2, 0, 30, 0, 0
    };
    mqtt_ready = 0;
    alert_reset_baselines();
    phase = 0;
    ping = 0;
    stage = 0;
    if (net_open(cfg.host, cfg.port) < 0) {
#ifdef HOME_DOS
        extern const char *net_dos_error(void);
        return fail(net_dos_error());
#else
        return fail("Cannot connect to broker (R retries)");
#endif
    }
    memcpy(b, base, sizeof(base));
    n = sizeof(base);
    if (*cfg.user) {
        b[7] |= 128;
        n += putstr(b + n, cfg.user);
    }
    if (*cfg.pass) {
        b[7] |= 64;
        n += putstr(b + n, cfg.pass);
    }
    if (packet(0x10, b, n) < 0)
        return -1;
    stage = 1;
    started = net_seconds();
    mqtt_error = "Waiting for CONNACK";
    return 0;
}

static int subscribe(void)
{
    unsigned char b[512];
    unsigned n = 2, i;
    b[0] = 0;
    b[1] = 1;
    for (i = 0; i < TOPIC_COUNT; i++) {
        n += putstr(b + n, topics[i]);
        b[n++] = 0;
    }
    if (packet(0x82, b, n) < 0)
        return -1;
    stage = 2;
    mqtt_error = "Subscribing";
    return 0;
}

static int dispatch(void)
{
    unsigned n, i, len;
    char topic[KEYLEN + 40], value[VAL];
    if (header == 0x20 && stage == 1) {
        if (remain != 2 || body[0] || body[1])
            return fail("Broker refused MQTT connection");
        return subscribe();
    }
    if (header == 0x90 && stage == 2) {
        if (remain != 2 + TOPIC_COUNT || body[0] || body[1] != 1)
            return fail("Invalid SUBACK");
        for (i = 2; i < 2 + REQUIRED_TOPICS; i++)
            if (body[i] != 0)
                return fail("Broker rejected subscription");
        stage = 3;
        mqtt_ready = 1;
        mqtt_error = "LIVE";
        return 0;
    }
    if (header == 0xd0 && remain == 0) {
        ping = 0;
        return 0;
    }
    if ((header & 0xf0) == 0x30 && stage >= 2) {
        if ((header & 6) || remain < 2)
            return fail("Unexpected PUBLISH QoS or length");
        if (remain > RXMAX)
            return 0;
        n = (unsigned)body[0] * 256U + body[1];
        if (!n || n >= sizeof(topic) || (unsigned long)n + 2 > remain)
            return 0;
        len = (unsigned)(remain - 2 - n);
        if (memchr(body + 2, 0, n) || memchr(body + 2 + n, 0, len))
            return 0;
        memcpy(topic, body + 2, n);
        topic[n] = 0;
        /* Do not truncate a state into a valid command token. */
        if (len >= VAL)
            return 0;
        memcpy(value, body + 2 + n, len);
        value[len] = 0;
        model_message_live(topic, value, (header & 1) != 0);
        return 1; /* A complete PUBLISH was delivered to the model. */
    }
    return fail("Unexpected MQTT packet");
}

static int feed(unsigned char c)
{
    if (!phase) {
        header = c;
        remain = 0;
        mult = 1;
        digits = 0;
        have = 0;
        phase = 1;
    } else if (phase == 1) {
        remain += (c & 127) * mult;
        digits++;
        if (c & 128) {
            if (digits == 4)
                return fail("Invalid MQTT remaining length");
            mult *= 128;
        } else if (!remain) {
            phase = 0;
            return dispatch();
        } else phase = 2;
    } else {
        if (have < RXMAX)
            body[(unsigned)have] = c;
        have++;
        if (have == remain) {
            phase = 0;
            return dispatch();
        }
    }
    return 0;
}

int mqtt_poll(void)
{
    int n, i, loops, r, messages = 0;
    unsigned long now;
    if (!stage)
        return 0;
    for (loops = 0; loops < 16; loops++) {
        n = net_read(rx, sizeof(rx), 0);
        if (n < 0)
            return fail("Broker disconnected (R retries)");
        if (!n)
            break;
        for (i = 0; i < n; i++) {
            r = feed(rx[i]);
            if (r < 0) return -1;
            messages += r;
        }
    }
    now = net_seconds();
    if (stage < 3 && now - started > 10)
        return fail("MQTT handshake timed out");
    if (ping && now - last_ping > 15)
        return fail("Broker ping timed out");
    if (!ping && stage == 3 && now - last_tx >= 20) {
        if (packet(0xc0, NULL, 0) < 0)
            return -1;
        ping = 1;
        last_ping = now;
    }
    return messages;
}

int mqtt_publish(const char *topic, const char *value)
{
    unsigned char b[KEYLEN + VAL + 48];
    unsigned n, len;
    if (!mqtt_ready)
        return -1;
    n = putstr(b, topic);
    len = (unsigned)strlen(value);
    if (n + len > sizeof(b))
        return -1;
    memcpy(b + n, value, len);
    return packet(0x30, b, n + len);
}

void mqtt_close(void)
{
    if (stage == 3)
        packet(0xe0, NULL, 0);
    net_close();
    stage = mqtt_ready = 0;
}
