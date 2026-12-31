/* icue-display-off: turns all iCUE lighting off while the monitor is off, and gives it back when the monitor
   comes on again. Windows reports the console display state (on / off / dimmed) to a hidden window; when the
   display has been off for CONFIRM_MS, this program takes exclusive lighting control of every iCUE device
   through the official iCUE SDK and paints all LEDs black. When the display returns it releases control and
   iCUE goes back to whatever profile it was running. No focus changes, no profile switching, no input.
   Windows keeps the display on during video playback and games, so this only happens when the screen
   really goes dark. Needs "iCUE SDK" enabled in iCUE > Settings > SDK. */
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <wchar.h>
#include "iCUESDK/iCUESDK.h"

static const GUID DISPLAY_STATE = { 0x6fe69556, 0x704a, 0x47a0, { 0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47 } };
#define CONFIRM_MS 3000   /* the display must stay off this long before the lights go off */
#define MIN_GAP_MS 10000  /* never turn the lights off more often than this */
#define TIMER_ID 1

static HWND g_wnd;
static volatile LONG g_connected;
static int g_dark, g_pending;
static ULONGLONG g_last;
static wchar_t g_log[MAX_PATH];
static CorsairDeviceInfo g_dev[CORSAIR_DEVICE_COUNT_MAX];
static int g_ndev;

static void logw(const wchar_t* fmt, ...) {
  if (!g_log[0]) return;
  WIN32_FILE_ATTRIBUTE_DATA fa;
  if (GetFileAttributesExW(g_log, GetFileExInfoStandard, &fa) && fa.nFileSizeLow > 262144) DeleteFileW(g_log);
  FILE* f = _wfopen(g_log, L"a, ccs=UTF-8"); if (!f) return;
  SYSTEMTIME st; GetLocalTime(&st);
  fwprintf(f, L"%04d-%02d-%02d %02d:%02d:%02d ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
  va_list ap; va_start(ap, fmt); vfwprintf(f, fmt, ap); va_end(ap); fputwc(L'\n', f); fclose(f);
}

static void on_session(void* ctx, const CorsairSessionStateChanged* e) {
  InterlockedExchange(&g_connected, e->state == CSS_Connected);
  logw(L"iCUE SDK session state %d (iCUE %d.%d.%d)", (int)e->state, e->details.serverHostVersion.major, e->details.serverHostVersion.minor, e->details.serverHostVersion.patch);
}

static void lights_off(void) {
  if (g_dark) return;
  if (!g_connected) { logw(L"display off, but not connected to iCUE (is iCUE SDK enabled?)"); return; }
  if (GetTickCount64() - g_last < MIN_GAP_MS) { logw(L"display off ignored (last change too recent)"); return; }
  g_last = GetTickCount64();
  CorsairDeviceFilter flt; flt.deviceTypeMask = (int)CDT_All;
  g_ndev = 0;
  if (CorsairGetDevices(&flt, CORSAIR_DEVICE_COUNT_MAX, g_dev, &g_ndev) != CE_Success) { logw(L"CorsairGetDevices failed"); g_ndev = 0; return; }
  static CorsairLedPosition pos[CORSAIR_DEVICE_LEDCOUNT_MAX]; static CorsairLedColor col[CORSAIR_DEVICE_LEDCOUNT_MAX];
  for (int i = 0; i < g_ndev; i++) {
    int n = 0, rc = CorsairRequestControl(g_dev[i].id, CAL_ExclusiveLightingControl), sc = -1;
    if (CorsairGetLedPositions(g_dev[i].id, CORSAIR_DEVICE_LEDCOUNT_MAX, pos, &n) == CE_Success && n > 0) {
      for (int k = 0; k < n; k++) { col[k].id = pos[k].id; col[k].r = col[k].g = col[k].b = 0; col[k].a = 255; }
      sc = CorsairSetLedColors(g_dev[i].id, n, col);
    }
    logw(L"  off: %hs (type 0x%X, %d LEDs) control=%d set=%d", g_dev[i].model, (unsigned)g_dev[i].type, n, rc, sc);
  }
  g_dark = 1;
  logw(L"display off: lights off on %d devices", g_ndev);
}

static void lights_on(void) {
  if (!g_dark) return;
  for (int i = 0; i < g_ndev; i++) CorsairReleaseControl(g_dev[i].id);
  g_dark = 0;
  logw(L"display on: control released on %d devices", g_ndev);
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
  if (m == WM_POWERBROADCAST && w == PBT_POWERSETTINGCHANGE) {
    POWERBROADCAST_SETTING* s = (POWERBROADCAST_SETTING*)l;
    if (IsEqualGUID(s->PowerSetting, DISPLAY_STATE) && s->DataLength >= sizeof(DWORD)) {
      DWORD st = *(DWORD*)s->Data;   /* 0 = off, 1 = on, 2 = dimmed */
      if (st == 0) { if (!g_dark && !g_pending) { g_pending = 1; SetTimer(h, TIMER_ID, CONFIRM_MS, NULL); } }
      else if (st == 1) { if (g_pending) { g_pending = 0; KillTimer(h, TIMER_ID); } lights_on(); }
    }
    return TRUE;
  }
  if (m == WM_TIMER && w == TIMER_ID) { KillTimer(h, TIMER_ID); if (g_pending) { g_pending = 0; lights_off(); } return 0; }
  if (m == WM_APP + 1) { lights_on(); DestroyWindow(h); return 0; }
  if (m == WM_DESTROY) { PostQuitMessage(0); return 0; }
  return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmd, int show) {
  if (cmd && wcsstr(cmd, L"--quit")) {            /* icue-display-off.exe --quit stops a running copy */
    HWND o = FindWindowW(L"icue-display-off", NULL); if (o) PostMessageW(o, WM_APP + 1, 0, 0);
    return 0;
  }
  HANDLE mx = CreateMutexW(NULL, TRUE, L"Local\\icue-display-off");
  if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
  wchar_t dir[MAX_PATH]; DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH);
  if (n && n < MAX_PATH - 40) { wcscat(dir, L"\\icue-msi-argb"); CreateDirectoryW(dir, NULL); swprintf(g_log, MAX_PATH, L"%s\\display-off.log", dir); }

  WNDCLASSW wc; ZeroMemory(&wc, sizeof wc);
  wc.lpfnWndProc = wndproc; wc.hInstance = inst; wc.lpszClassName = L"icue-display-off";
  RegisterClassW(&wc);
  g_wnd = CreateWindowExW(WS_EX_TOOLWINDOW, L"icue-display-off", L"iCUE display off", WS_POPUP, 0, 0, 0, 0, NULL, NULL, inst, NULL);  /* never shown */
  if (!g_wnd) return 1;
  if (!RegisterPowerSettingNotification(g_wnd, &DISPLAY_STATE, DEVICE_NOTIFY_WINDOW_HANDLE)) { logw(L"RegisterPowerSettingNotification failed %lu", GetLastError()); return 1; }
  CorsairError ce = CorsairConnect(on_session, NULL);
  logw(L"started (CorsairConnect=%d)", (int)ce);

  MSG msg; while (GetMessageW(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
  CorsairDisconnect();
  logw(L"stopped");
  if (mx) CloseHandle(mx);
  return 0;
}
