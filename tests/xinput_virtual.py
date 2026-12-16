"""Optional kernel integration test. Requires python-evdev, uinput access and no physical pads."""
import subprocess
import sys

from evdev import AbsInfo, UInput, ecodes as e


def expect(line):
    actual = probe.stdout.readline().strip()
    if actual != line:
        raise RuntimeError(f"expected {line!r}, got {actual!r}")


stick = AbsInfo(0, -32768, 32767, 0, 0, 0)
caps = {
    e.EV_FF: [e.FF_RUMBLE],
    e.EV_KEY: [e.BTN_A, e.BTN_B, e.BTN_X, e.BTN_Y, e.BTN_START],
    e.EV_ABS: [(e.ABS_X, stick), (e.ABS_Y, stick),
               (e.ABS_Z, AbsInfo(0, 0, 255, 0, 0, 0)),
               (e.ABS_HAT0X, AbsInfo(0, -1, 1, 0, 0, 0))],
}
with subprocess.Popen([sys.argv[1], "--virtual"], stdout=subprocess.PIPE, text=True) as probe:
    expect("ready")
    with UInput(caps, name="anywin test controller") as pad:
        expect("connected")
        pad.write(e.EV_KEY, e.BTN_A, 1)
        pad.write(e.EV_ABS, e.ABS_HAT0X, -1)
        pad.write(e.EV_ABS, e.ABS_X, 32767)
        pad.write(e.EV_ABS, e.ABS_Y, -32768)
        pad.write(e.EV_ABS, e.ABS_Z, 128)
        pad.syn()
        started = False
        for event in pad.read_loop():
            if event.type == e.EV_UINPUT and event.code == e.UI_FF_UPLOAD:
                upload = pad.begin_upload(event.value)
                rumble = upload.effect.u.ff_rumble_effect
                upload.retval = 0
                pad.end_upload(upload)
                assert (rumble.strong_magnitude, rumble.weak_magnitude) == (12345, 4567)
            elif event.type == e.EV_FF:
                if event.value:
                    started = True
                else:
                    assert started
                    break
        expect("disconnect")
    expect("xinput: ok")
    assert probe.wait() == 0
