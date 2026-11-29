#include "log.h"

#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

namespace tbzlog {
namespace {

HANDLE g_file = INVALID_HANDLE_VALUE;
CRITICAL_SECTION g_cs;
bool g_cs_init = false;
wchar_t g_path[MAX_PATH] = {0};
constexpr DWORD kMaxSize = 256 * 1024;
constexpr DWORD kKeepSize = 128 * 1024;

void write_raw(const char* data, int len) {
  if (g_file == INVALID_HANDLE_VALUE || len <= 0) return;
  DWORD written = 0;
  WriteFile(g_file, data, (DWORD)len, &written, nullptr);
}

// 文件超过上限时截断前半部分，避免长期使用后日志无限增长。
void trim_if_needed() {
  LARGE_INTEGER size = {0};
  if (!GetFileSizeEx(g_file, &size)) return;
  if (size.QuadPart <= kMaxSize) return;

  HANDLE in = CreateFileW(g_path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                          nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (in == INVALID_HANDLE_VALUE) return;

  LARGE_INTEGER from = {0};
  from.QuadPart = size.QuadPart - kKeepSize;
  if (from.QuadPart < 0) from.QuadPart = 0;
  SetFilePointerEx(in, from, nullptr, FILE_BEGIN);

  char buf[4096];
  DWORD got = 0;
  SetFilePointer(g_file, 0, nullptr, FILE_BEGIN);
  SetEndOfFile(g_file);
  while (ReadFile(in, buf, sizeof(buf), &got, nullptr) && got > 0) {
    write_raw(buf, (int)got);
  }
  CloseHandle(in);
}

}  // namespace

void open(const wchar_t* dir) {
  if (!g_cs_init) {
    InitializeCriticalSection(&g_cs);
    g_cs_init = true;
  }

  wchar_t candidate[MAX_PATH];
  _snwprintf_s(candidate, MAX_PATH, _TRUNCATE, L"%s\\Toolbag5ChineseRuntime.log", dir);
  g_file = CreateFileW(candidate, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                       CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (g_file != INVALID_HANDLE_VALUE) {
    wcscpy_s(g_path, MAX_PATH, candidate);
    return;
  }

  // 回退到用户目录（安装在 Program Files 且未提权时常见）
  wchar_t base[MAX_PATH];
  DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
  if (n > 0 && n < MAX_PATH) {
    wchar_t folder[MAX_PATH];
    _snwprintf_s(folder, MAX_PATH, _TRUNCATE, L"%s\\Toolbag5Chinese", base);
    CreateDirectoryW(folder, nullptr);
    _snwprintf_s(candidate, MAX_PATH, _TRUNCATE, L"%s\\Toolbag5ChineseRuntime.log", folder);
    g_file = CreateFileW(candidate, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (g_file != INVALID_HANDLE_VALUE) {
      wcscpy_s(g_path, MAX_PATH, candidate);
    }
  }
}

void close() {
  if (g_file != INVALID_HANDLE_VALUE) {
    CloseHandle(g_file);
    g_file = INVALID_HANDLE_VALUE;
  }
}

void write(const char* line) {
  if (g_file == INVALID_HANDLE_VALUE || !line) return;
  if (g_cs_init) EnterCriticalSection(&g_cs);
  trim_if_needed();
  write_raw(line, (int)strlen(line));
  write_raw("\r\n", 2);
  if (g_cs_init) LeaveCriticalSection(&g_cs);
}

void printf(const char* fmt, ...) {
  char buf[1024];
  va_list ap;
  va_start(ap, fmt);
  int n = _vsnprintf_s(buf, sizeof(buf), _TRUNCATE, fmt, ap);
  va_end(ap);
  if (n > 0) write(buf);
}

const wchar_t* path() { return g_path; }

}  // namespace tbzlog
