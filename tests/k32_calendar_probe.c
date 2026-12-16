#include <windows.h>
#include <stdio.h>

static int fails, calls;
#define CHECK(expr) do { if (expr) printf("ok %s\n", #expr); \
    else { printf("FAIL line %d: %s\n", __LINE__, #expr); fails++; } } while (0)

static BOOL CALLBACK day(char *text, CALID id)
{
    CHECK(id == CAL_GREGORIAN && !strcmp(text, "Monday"));
    calls++;
    return FALSE;
}

int main(void)
{
    DWORD value;
    char buf[8];
    CHECK(GetCalendarInfoA(0x409, CAL_GREGORIAN, CAL_SMONTHNAME1, NULL, 0, NULL) == 8);
    CHECK(!GetCalendarInfoA(0x409, CAL_GREGORIAN, CAL_SMONTHNAME1, buf, 7, NULL)
          && GetLastError() == ERROR_INSUFFICIENT_BUFFER);
    CHECK(GetCalendarInfoA(0x409, CAL_GREGORIAN, CAL_SMONTHNAME1, buf, 8, NULL) == 8
          && !strcmp(buf, "January"));
    CHECK(GetCalendarInfoA(0x409, CAL_GREGORIAN, CAL_ICALINTVALUE | CAL_RETURN_NUMBER, NULL, 0, &value) == 4
          && value == CAL_GREGORIAN);
    CHECK(GetCalendarInfoW(0x409, CAL_GREGORIAN, CAL_ICALINTVALUE | CAL_RETURN_NUMBER, NULL, 0, &value) == 2
          && value == CAL_GREGORIAN);
    CHECK(EnumCalendarInfoExA(day, 0x409, CAL_GREGORIAN, CAL_SDAYNAME1) && calls == 1);

    FILETIME ft;
    SYSTEMTIME st;
    WORD date, time;
    WORD leap = (20 << 9) | (2 << 5) | 29;
    WORD last = (23 << 11) | (59 << 5) | 29;
    CHECK(DosDateTimeToFileTime(leap, last, &ft) && FileTimeToSystemTime(&ft, &st)
          && st.wYear == 2000 && st.wMonth == 2 && st.wDay == 29 && st.wHour == 23
          && st.wMinute == 59 && st.wSecond == 58);
    CHECK(FileTimeToDosDateTime(&ft, &date, &time) && date == leap && time == last);
    st.wMilliseconds = 1;
    CHECK(SystemTimeToFileTime(&st, &ft) && FileTimeToDosDateTime(&ft, &date, &time)
          && date == ((20 << 9) | (3 << 5) | 1) && time == 0);
    CHECK(!DosDateTimeToFileTime(leap + (1 << 9), 0, &ft));
    CHECK(!DosDateTimeToFileTime(leap, 30, &ft));
    CHECK(DosDateTimeToFileTime(33, 0, &ft) && FileTimeToDosDateTime(&ft, &date, &time)
          && date == 33 && time == 0);
    CHECK(DosDateTimeToFileTime(0xff9f, last, &ft) && FileTimeToDosDateTime(&ft, &date, &time)
          && date == 0xff9f && time == last);
    ft.dwLowDateTime = ft.dwHighDateTime = 0;
    CHECK(!FileTimeToDosDateTime(&ft, &date, &time));
    printf("done fails=%d\n", fails);
    return fails != 0;
}
