/* XInput over Linux evdev. Poll on demand, with no input thread or display dependency. */
#include "aw.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <pthread.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define ERROR_DEVICE_NOT_CONNECTED 1167
#define ERROR_BAD_ARGUMENTS 160
#define ERROR_EMPTY 4306
#define PAD_COUNT 4
#define QUEUE_SIZE 32

struct gamepad {
    WORD buttons;
    BYTE lt, rt;
    SHORT lx, ly, rx, ry;
};
struct state { DWORD packet; struct gamepad pad; };
struct motors { WORD left, right; };
struct capabilities { BYTE type, subtype; WORD flags; struct gamepad pad; struct motors motors; };
struct stroke { WORD key, unicode, flags; BYTE index, hid; };

static const struct { int code; WORD mask, vk; } buttons[] = {
    {BTN_DPAD_UP, 1, 0x5810}, {BTN_DPAD_DOWN, 2, 0x5811},
    {BTN_DPAD_LEFT, 4, 0x5812}, {BTN_DPAD_RIGHT, 8, 0x5813},
    {BTN_START, 16, 0x5814}, {BTN_SELECT, 32, 0x5815},
    {BTN_THUMBL, 64, 0x5816}, {BTN_THUMBR, 128, 0x5817},
    {BTN_TL, 256, 0x5805}, {BTN_TR, 512, 0x5804},
    {BTN_A, 0x1000, 0x5800}, {BTN_B, 0x2000, 0x5801},
    {BTN_X, 0x4000, 0x5802}, {BTN_Y, 0x8000, 0x5803},
};
static const int axes[] = {ABS_X, ABS_Y, ABS_RX, ABS_RY, ABS_Z, ABS_RZ, ABS_BRAKE, ABS_GAS,
                           ABS_HAT0X, ABS_HAT0Y};
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define BITSET(a, n) ((a)[(n) / 8] & (1u << ((n) % 8)))

struct device {
    int fd, number, effect;
    bool connected, dropped;
    struct input_absinfo abs[ABS_HAT0Y + 1];
    BYTE keys[KEY_CNT / 8];
    struct capabilities caps;
    struct gamepad last_report;
    struct state state;
    struct motors requested;
    struct stroke queue[QUEUE_SIZE];
    unsigned head, tail;
};
static struct device devices[PAD_COUNT];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static bool enabled = true;

static int scale(const struct input_absinfo *a, int range)
{
    int64_t span = (int64_t)a->maximum - a->minimum;
    if (span <= 0 || a->value <= a->minimum) return 0;
    if (a->value >= a->maximum) return range;
    return (((int64_t)a->value - a->minimum) * range + span / 2) / span;
}

static SHORT stick(const struct input_absinfo *a, bool invert)
{
    if (a->maximum <= a->minimum) return 0;
    int v = scale(a, 65535) - 32768;
    return invert ? (v == -32768 ? 32767 : -v) : v;
}

/* Some drivers report a digital press alongside the analog trigger. Prefer the analog value. */
static BYTE trigger(const struct device *d, int axis, int alternate, int button)
{
    const struct input_absinfo *a = &d->abs[axis];
    if (a->maximum <= a->minimum) a = &d->abs[alternate];
    if (a->maximum > a->minimum) return scale(a, 255);
    return BITSET(d->keys, button) ? 255 : 0;
}

static struct gamepad translate(const struct device *d)
{
    const struct input_absinfo *a = d->abs;
    struct gamepad g = {
        .lx = stick(a + ABS_X, false), .ly = stick(a + ABS_Y, true),
        .rx = stick(a + ABS_RX, false), .ry = stick(a + ABS_RY, true),
        .lt = trigger(d, ABS_Z, ABS_BRAKE, BTN_TL2),
        .rt = trigger(d, ABS_RZ, ABS_GAS, BTN_TR2),
    };
    for (unsigned i = 0; i < COUNT(buttons); i++)
        if (BITSET(d->keys, buttons[i].code)) g.buttons |= buttons[i].mask;
    int x = a[ABS_HAT0X].value, y = a[ABS_HAT0Y].value;
    g.buttons |= (x < 0 ? 4 : x > 0 ? 8 : 0) | (y < 0 ? 1 : y > 0 ? 2 : 0);
    return g;
}

static void enqueue(struct device *d, WORD key, bool down)
{
    if (d->tail - d->head == QUEUE_SIZE) d->head++;
    d->queue[d->tail++ % QUEUE_SIZE] = (struct stroke){
        .key = key, .flags = down ? 1 : 2, .index = d - devices,
    };
}

static WORD direction(int x, int y, WORD base)
{
    static const int offsets[3][3] = {{7, 1, 6}, {3, -1, 2}, {4, 0, 5}};
    int col = x < -20000 ? 0 : x > 20000 ? 2 : 1;
    int row = y < -20000 ? 0 : y > 20000 ? 2 : 1;
    return offsets[row][col] < 0 ? 0 : base + offsets[row][col];
}

static void transition(struct device *d, WORD before, WORD after)
{
    if (before == after) return;
    if (before) enqueue(d, before, false);
    if (after) enqueue(d, after, true);
}

/* Publish whole reports only. Keep short presses even when both edges arrive in one read. */
static void publish(struct device *d)
{
    struct gamepad old = d->state.pad, g = enabled ? d->last_report : (struct gamepad){0};
    if (!memcmp(&old, &g, sizeof g)) return;
    d->state.pad = g;
    d->state.packet++;
    if (!enabled) return;
    for (unsigned i = 0; i < COUNT(buttons); i++)
        if ((old.buttons ^ g.buttons) & buttons[i].mask)
            enqueue(d, buttons[i].vk, g.buttons & buttons[i].mask);
    if ((old.lt > 30) != (g.lt > 30)) enqueue(d, 0x5806, g.lt > 30);
    if ((old.rt > 30) != (g.rt > 30)) enqueue(d, 0x5807, g.rt > 30);
    transition(d, direction(old.lx, old.ly, 0x5820), direction(g.lx, g.ly, 0x5820));
    transition(d, direction(old.rx, old.ry, 0x5830), direction(g.rx, g.ry, 0x5830));
}

static void report(struct device *d)
{
    d->last_report = translate(d);
    publish(d);
}

static bool snapshot(struct device *d)
{
    if (ioctl(d->fd, EVIOCGKEY(sizeof d->keys), d->keys) < 0) return false;
    for (unsigned i = 0; i < COUNT(axes); i++) {
        int code = axes[i];
        if (ioctl(d->fd, EVIOCGABS(code), &d->abs[code]) < 0)
            d->abs[code] = (struct input_absinfo){0};
    }
    report(d);
    return true;
}

static bool drain(struct device *d)
{
    struct input_event events[32];
    for (;;) {
        ssize_t n = read(d->fd, events, sizeof events);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return n < 0 && errno == EAGAIN;
        for (unsigned i = 0; i < n / sizeof *events; i++) {
            const struct input_event *e = events + i;
            if (e->type == EV_SYN && e->code == SYN_DROPPED) d->dropped = true;
            if (e->type == EV_SYN && e->code == SYN_REPORT) {
                if (d->dropped) {
                    if (!snapshot(d)) return false;
                    d->dropped = false;
                } else report(d);
            } else if (!d->dropped && e->type == EV_ABS && e->code < COUNT(d->abs)) {
                d->abs[e->code].value = e->value;
            } else if (!d->dropped && e->type == EV_KEY && e->code < KEY_CNT) {
                BYTE mask = 1u << (e->code % 8);
                if (e->value) d->keys[e->code / 8] |= mask;
                else d->keys[e->code / 8] &= ~mask;
            }
        }
    }
}

static void connect_pad(struct device *d, int number, const char *path)
{
    int flags = O_NONBLOCK | O_CLOEXEC;
    int fd = open(path, O_RDWR | flags);
    bool writable = fd >= 0;
    if (!writable) fd = open(path, O_RDONLY | flags);
    if (fd < 0) return;
    BYTE keys[KEY_CNT / 8] = {0}, ff[FF_CNT / 8] = {0};
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys) < 0 || !BITSET(keys, BTN_SOUTH)) {
        close(fd);
        return;
    }
    *d = (struct device){.fd = fd, .number = number, .effect = -1};
    if (!snapshot(d)) {
        close(fd);
        return;
    }
    d->connected = true;
    d->caps.type = d->caps.subtype = 1;
    struct gamepad *g = &d->caps.pad;
    for (unsigned i = 0; i < COUNT(buttons); i++)
        if (BITSET(keys, buttons[i].code)) g->buttons |= buttons[i].mask;
    if (d->abs[ABS_HAT0X].maximum) g->buttons |= 12;
    if (d->abs[ABS_HAT0Y].maximum) g->buttons |= 3;
    if (d->abs[ABS_Z].maximum || d->abs[ABS_BRAKE].maximum || BITSET(keys, BTN_TL2)) g->lt = 255;
    if (d->abs[ABS_RZ].maximum || d->abs[ABS_GAS].maximum || BITSET(keys, BTN_TR2)) g->rt = 255;
    if (d->abs[ABS_X].maximum) g->lx = 32767;
    if (d->abs[ABS_Y].maximum) g->ly = 32767;
    if (d->abs[ABS_RX].maximum) g->rx = 32767;
    if (d->abs[ABS_RY].maximum) g->ry = 32767;
    if (writable && ioctl(fd, EVIOCGBIT(EV_FF, sizeof ff), ff) >= 0 && BITSET(ff, FF_RUMBLE)) {
        d->caps.flags = 1;
        d->caps.motors = (struct motors){65535, 65535};
    }
}

/* Keep occupied slots stable. Share a single scan across repeated queries for absent players. */
static void discover(void)
{
    static int64_t next_scan;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    if (ts.tv_sec < next_scan) return;
    next_scan = ts.tv_sec + 1;
    DIR *dir = opendir("/dev/input");
    if (!dir) return;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        int number;
        char extra, path[64];
        if (sscanf(entry->d_name, "event%d%c", &number, &extra) != 1) continue;
        struct device *slot = NULL;
        bool known = false;
        for (unsigned i = 0; i < PAD_COUNT; i++) {
            struct device *d = &devices[i];
            if (d->connected && d->number == number) known = true;
            if (!d->connected && !slot) slot = d;
        }
        if (!slot) break;
        if (known) continue;
        snprintf(path, sizeof path, "/dev/input/event%d", number);
        connect_pad(slot, number, path);
    }
    closedir(dir);
}

static void refresh(struct device *d)
{
    if (d->connected && !drain(d)) {
        close(d->fd);
        d->connected = false;
    }
}

static struct device *poll_pad(DWORD index)
{
    struct device *d = &devices[index];
    refresh(d);
    if (!d->connected) discover();
    return d->connected ? d : NULL;
}

static bool vibrate(struct device *d)
{
    if (!d->caps.flags) return true;
    bool play = enabled && (d->requested.left || d->requested.right);
    if (play) {
        struct ff_effect effect = {.type = FF_RUMBLE, .id = d->effect, .replay.length = 0x7fff};
        effect.u.rumble.strong_magnitude = d->requested.left;
        effect.u.rumble.weak_magnitude = d->requested.right;
        if (ioctl(d->fd, EVIOCSFF, &effect) < 0) return false;
        d->effect = effect.id;
    } else if (d->effect < 0) return true;
    struct input_event event = {.type = EV_FF, .code = d->effect, .value = play};
    return write(d->fd, &event, sizeof event) == sizeof event;
}

API(xinput1_4, DWORD, XInputGetState, (DWORD index, struct state *state))
{
    if (index >= PAD_COUNT || !state) return ERROR_BAD_ARGUMENTS;
    pthread_mutex_lock(&lock);
    struct device *d = poll_pad(index);
    if (d) *state = d->state;
    pthread_mutex_unlock(&lock);
    return d ? 0 : ERROR_DEVICE_NOT_CONNECTED;
}

API(xinput1_4, DWORD, XInputSetState, (DWORD index, const struct motors *vibration))
{
    if (index >= PAD_COUNT || !vibration) return ERROR_BAD_ARGUMENTS;
    pthread_mutex_lock(&lock);
    struct device *d = poll_pad(index);
    DWORD result = ERROR_DEVICE_NOT_CONNECTED;
    if (d) {
        d->requested = *vibration;
        result = vibrate(d) ? 0 : 31; /* ERROR_GEN_FAILURE */
    }
    pthread_mutex_unlock(&lock);
    return result;
}

API(xinput1_4, DWORD, XInputGetCapabilities, (DWORD index, DWORD flags, struct capabilities *caps))
{
    if (index >= PAD_COUNT || !caps || flags > 1) return ERROR_BAD_ARGUMENTS;
    pthread_mutex_lock(&lock);
    struct device *d = poll_pad(index);
    if (d) *caps = d->caps;
    pthread_mutex_unlock(&lock);
    return d ? 0 : ERROR_DEVICE_NOT_CONNECTED;
}

API(xinput1_4, DWORD, XInputGetBatteryInformation, (DWORD index, BYTE type, BYTE *battery))
{
    if (index >= PAD_COUNT || !battery || type > 1) return ERROR_BAD_ARGUMENTS;
    pthread_mutex_lock(&lock);
    struct device *d = poll_pad(index);
    if (d) {
        battery[0] = type ? 0 : 255; /* no headset, unknown gamepad battery */
        battery[1] = 0;
    }
    pthread_mutex_unlock(&lock);
    return d ? 0 : ERROR_DEVICE_NOT_CONNECTED;
}

API(xinput1_4, DWORD, XInputGetKeystroke, (DWORD index, DWORD flags, struct stroke *keystroke))
{
    if ((index >= PAD_COUNT && index != 255) || flags || !keystroke) return ERROR_BAD_ARGUMENTS;
    pthread_mutex_lock(&lock);
    DWORD result = ERROR_DEVICE_NOT_CONNECTED;
    for (DWORD i = 0; i < PAD_COUNT; i++) {
        if (index != 255 && index != i) continue;
        struct device *d = poll_pad(i);
        if (!d) continue;
        result = ERROR_EMPTY;
        if (d->head != d->tail) {
            *keystroke = d->queue[d->head++ % QUEUE_SIZE];
            result = 0;
            break;
        }
    }
    pthread_mutex_unlock(&lock);
    return result;
}

API(xinput1_4, void, XInputEnable, (BOOL enable))
{
    pthread_mutex_lock(&lock);
    if (enabled != !!enable) {
        /* Consume input accumulated while disabled before exposing the latest complete report. */
        if (enable)
            for (unsigned i = 0; i < PAD_COUNT; i++) refresh(&devices[i]);
        enabled = !!enable;
        for (unsigned i = 0; i < PAD_COUNT; i++) {
            struct device *d = &devices[i];
            if (!d->connected) continue;
            d->head = d->tail = 0;
            publish(d);
            vibrate(d);
        }
    }
    pthread_mutex_unlock(&lock);
}

/* the older names are the same library */
ALIAS(xinput1_3, XInputGetState, __aw_xinput1_4_XInputGetState);
ALIAS(xinput1_3, XInputSetState, __aw_xinput1_4_XInputSetState);
ALIAS(xinput1_3, XInputGetCapabilities, __aw_xinput1_4_XInputGetCapabilities);
ALIAS(xinput1_3, XInputGetBatteryInformation, __aw_xinput1_4_XInputGetBatteryInformation);
ALIAS(xinput1_3, XInputGetKeystroke, __aw_xinput1_4_XInputGetKeystroke);
ALIAS(xinput1_3, XInputEnable, __aw_xinput1_4_XInputEnable);
ALIAS(xinput9_1_0, XInputGetState, __aw_xinput1_4_XInputGetState);
ALIAS(xinput9_1_0, XInputSetState, __aw_xinput1_4_XInputSetState);
ALIAS(xinput9_1_0, XInputGetCapabilities, __aw_xinput1_4_XInputGetCapabilities);
