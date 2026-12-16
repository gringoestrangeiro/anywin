/* Exercise the Windows ABI on either architecture, with or without a controller attached.
 * With --virtual, tests/xinput_virtual.py drives the probe through the kernel's evdev path. */
#include <windows.h>
#include <xinput.h>
#include <stdio.h>
#include <string.h>

#define CHECK(expr) do { if (!(expr)) { printf("FAIL line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

int main(int argc, char **argv)
{
    XINPUT_STATE s;
    XINPUT_CAPABILITIES caps;
    XINPUT_BATTERY_INFORMATION battery;
    XINPUT_KEYSTROKE key;
    XINPUT_VIBRATION motors = {0};
    CHECK(XInputGetState(4, &s) == ERROR_BAD_ARGUMENTS);
    CHECK(XInputGetState(0, NULL) == ERROR_BAD_ARGUMENTS);
    CHECK(XInputGetCapabilities(0, 2, &caps) == ERROR_BAD_ARGUMENTS);
    CHECK(XInputGetKeystroke(4, 0, &key) == ERROR_BAD_ARGUMENTS);
    CHECK(XInputSetState(4, &motors) == ERROR_BAD_ARGUMENTS);
    for (DWORD i = 0; i < XUSER_MAX_COUNT; i++) {
        DWORD status = XInputGetState(i, &s);
        CHECK(status == ERROR_SUCCESS || status == ERROR_DEVICE_NOT_CONNECTED);
        CHECK(XInputGetCapabilities(i, XINPUT_FLAG_GAMEPAD, &caps) == status);
        CHECK(XInputGetBatteryInformation(i, BATTERY_DEVTYPE_GAMEPAD, &battery) == status);
        if (!status) CHECK(caps.Type == XINPUT_DEVTYPE_GAMEPAD);
    }
    if (argc == 2 && !strcmp(argv[1], "--virtual")) {
        CHECK(XInputGetState(0, &s) == ERROR_DEVICE_NOT_CONNECTED);
        puts("ready");
        fflush(stdout);
        for (int i = 0; i < 500 && XInputGetState(0, &s); i++) Sleep(10);
        CHECK(!XInputGetState(0, &s));
        CHECK(!XInputGetCapabilities(0, 0, &caps));
        CHECK(caps.Gamepad.wButtons & XINPUT_GAMEPAD_A);
        CHECK(caps.Gamepad.bLeftTrigger == 255);
        CHECK(!s.Gamepad.wButtons);
        DWORD packet = s.dwPacketNumber;
        puts("connected");
        fflush(stdout);
        for (int i = 0; i < 500; i++) {
            CHECK(!XInputGetState(0, &s));
            if (s.dwPacketNumber != packet) break;
            Sleep(10);
        }
        CHECK(s.dwPacketNumber != packet);
        CHECK(s.Gamepad.wButtons == (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_DPAD_LEFT));
        CHECK(s.Gamepad.sThumbLX == 32767 && s.Gamepad.sThumbLY == 32767);
        CHECK(s.Gamepad.bLeftTrigger == 128);
        CHECK(!XInputGetKeystroke(XUSER_INDEX_ANY, 0, &key));
        CHECK(key.VirtualKey == VK_PAD_DPAD_LEFT && key.Flags == XINPUT_KEYSTROKE_KEYDOWN);
        CHECK(!XInputGetKeystroke(0, 0, &key) && key.VirtualKey == VK_PAD_A);
        packet = s.dwPacketNumber;
        CHECK(!XInputGetState(0, &s) && s.dwPacketNumber == packet);
        XInputEnable(FALSE);
        CHECK(!XInputGetState(0, &s) && !s.Gamepad.wButtons && !s.Gamepad.sThumbLX);
        CHECK(XInputGetKeystroke(0, 0, &key) == ERROR_EMPTY);
        XInputEnable(TRUE);
        CHECK(!XInputGetState(0, &s) && (s.Gamepad.wButtons & XINPUT_GAMEPAD_A));
        CHECK(caps.Flags & XINPUT_CAPS_FFB_SUPPORTED);
        motors.wLeftMotorSpeed = 12345;
        motors.wRightMotorSpeed = 4567;
        CHECK(!XInputSetState(0, &motors));
        motors.wLeftMotorSpeed = motors.wRightMotorSpeed = 0;
        CHECK(!XInputSetState(0, &motors));
        puts("disconnect");
        fflush(stdout);
        for (int i = 0; i < 500 && !XInputGetState(0, &s); i++) Sleep(10);
        CHECK(XInputGetState(0, &s) == ERROR_DEVICE_NOT_CONNECTED);
    }
    puts("xinput: ok");
    return 0;
}
