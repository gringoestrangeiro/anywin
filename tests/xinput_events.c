/* Feed complete and partial evdev reports through nonblocking pipes, even on CI without uinput. */
#include "../runtime/xinput.c"
#include <assert.h>

static int attach(unsigned index)
{
    int p[2];
    assert(pipe2(p, O_NONBLOCK) == 0);
    struct device *d = devices + index;
    d->connected = true;
    d->fd = p[0];
    d->abs[ABS_X] = (struct input_absinfo){.minimum = -32768, .maximum = 32767};
    d->abs[ABS_RZ].maximum = 1023;
    return p[1];
}

static void send_event(int fd, int type, int code, int value)
{
    struct input_event e = {.type = type, .code = code, .value = value};
    assert(write(fd, &e, sizeof e) == sizeof e);
}

int main(void)
{
    int a = attach(0), b = attach(1);
    struct state s;
    struct stroke key;
    send_event(b, EV_KEY, BTN_START, 1);
    assert(!__aw_xinput1_4_XInputGetState(1, &s) && !s.packet);
    send_event(b, EV_SYN, SYN_REPORT, 0);
    send_event(b, EV_KEY, BTN_START, 0);
    send_event(b, EV_SYN, SYN_REPORT, 0);
    assert(!__aw_xinput1_4_XInputGetState(1, &s) && s.packet == 2 && !s.pad.buttons);
    assert(!__aw_xinput1_4_XInputGetKeystroke(255, 0, &key));
    assert(key.index == 1 && key.key == 0x5814 && key.flags == 1);
    assert(!__aw_xinput1_4_XInputGetKeystroke(1, 0, &key) && key.flags == 2);
    assert(__aw_xinput1_4_XInputGetKeystroke(1, 0, &key) == ERROR_EMPTY);

    send_event(a, EV_KEY, BTN_DPAD_UP, 1);
    send_event(a, EV_KEY, BTN_TL2, 1);
    send_event(a, EV_KEY, BTN_TR2, 1); /* Does not override the analog axis. */
    send_event(a, EV_ABS, ABS_X, -32768);
    send_event(a, EV_ABS, ABS_RZ, 512);
    send_event(a, EV_SYN, SYN_REPORT, 0);
    assert(!__aw_xinput1_4_XInputGetState(0, &s) && s.packet == 1);
    assert(s.pad.buttons == 1 && s.pad.lt == 255 && s.pad.rt == 128 && s.pad.lx == -32768);
    assert(!__aw_xinput1_4_XInputGetState(1, &s) && !s.pad.buttons);
    __aw_xinput1_4_XInputEnable(FALSE);
    assert(!__aw_xinput1_4_XInputGetState(0, &s) && !s.pad.buttons && !s.pad.lt);
    send_event(a, EV_KEY, BTN_DPAD_UP, 0);
    send_event(a, EV_SYN, SYN_REPORT, 0);
    __aw_xinput1_4_XInputEnable(TRUE);
    assert(!__aw_xinput1_4_XInputGetState(0, &s) && !s.pad.buttons && s.pad.lt == 255);
    assert(!__aw_xinput1_4_XInputGetKeystroke(0, 0, &key) && key.key == 0x5806);
    close(a);
    close(b);
    puts("xinput events: ok");
    return 0;
}
