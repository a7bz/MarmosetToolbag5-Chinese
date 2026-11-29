#include "file_redirect.h"
#include "log.h"

#include <windows.h>
#include <winternl.h>

#include <stddef.h>
#include <string.h>
#include <wchar.h>

#include <string>
#include <utility>
#include <vector>

namespace redirect {
namespace {

using CreateFileWFn = HANDLE(WINAPI*)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD,
                                      DWORD, HANDLE);
using CreateFileAFn = HANDLE(WINAPI*)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD,
                                      DWORD, HANDLE);

wchar_t g_target[MAX_PATH * 2] = {0};
wchar_t g_replacement[MAX_PATH * 2] = {0};
char g_replacement_a[MAX_PATH * 2] = {0};
volatile LONG g_slots = 0;

CreateFileWFn g_origW = nullptr;
CreateFileAFn g_origA = nullptr;
CreateFileWFn g_kernel32W = nullptr;
CreateFileAFn g_kernel32A = nullptr;

struct ModuleInfo {
  uint8_t* base;
  uint32_t size;
  std::wstring name;
};

// PEB / 模块链表的最小结构定义。winternl.h 的结构体在不同 SDK 里被裁剪过
// （没有 DllBase / BaseDllName 等字段），所以按稳定的 ABI 偏移自己声明。
struct LdrEntry {
  LIST_ENTRY inLoadOrderLinks;      // 0x00
  LIST_ENTRY inMemoryOrderLinks;    // 0x10
  LIST_ENTRY inInitOrderLinks;      // 0x20
  void* dllBase;                    // 0x30
  void* entryPoint;                 // 0x38
  uint32_t sizeOfImage;             // 0x40
  UNICODE_STRING fullDllName;       // 0x48
  UNICODE_STRING baseDllName;       // 0x58
};

struct LdrData {
  uint32_t length;                  // 0x00
  uint8_t initialized;              // 0x04
  uint8_t pad[3];
  void* ssHandle;                   // 0x08
  LIST_ENTRY inLoadOrder;           // 0x10
  LIST_ENTRY inMemoryOrder;         // 0x20
};

static_assert(sizeof(void*) == 8, "Toolbag 5 is 64-bit only");
static_assert(offsetof(LdrEntry, inMemoryOrderLinks) == 0x10, "LDR layout");
static_assert(offsetof(LdrEntry, dllBase) == 0x30, "LDR layout");
static_assert(offsetof(LdrEntry, sizeOfImage) == 0x40, "LDR layout");
static_assert(offsetof(LdrEntry, baseDllName) == 0x58, "LDR layout");
static_assert(offsetof(LdrData, inMemoryOrder) == 0x20, "PEB_LDR_DATA layout");

// 从 PEB 读取模块列表。不走 GetModuleHandle / EnumProcessModules，
// 这样在 DllMain（loader lock 内）调用也是安全的。
std::vector<ModuleInfo> loaded_modules() {
  std::vector<ModuleInfo> out;
  auto* peb = (void**)NtCurrentTeb()->ProcessEnvironmentBlock;
  if (!peb) return out;
  auto* ldr = (LdrData*)peb[3];  // PEB + 0x18
  if (!ldr) return out;

  LIST_ENTRY* head = &ldr->inMemoryOrder;
  for (LIST_ENTRY* e = head->Flink; e && e != head; e = e->Flink) {
    auto* entry = CONTAINING_RECORD(e, LdrEntry, inMemoryOrderLinks);
    ModuleInfo m;
    m.base = (uint8_t*)entry->dllBase;
    m.size = entry->sizeOfImage;
    if (entry->baseDllName.Buffer && entry->baseDllName.Length > 0) {
      m.name.assign(entry->baseDllName.Buffer,
                    entry->baseDllName.Length / sizeof(wchar_t));
    }
    if (m.base) out.push_back(std::move(m));
  }
  return out;
}

const ModuleInfo* find_module(const std::vector<ModuleInfo>& mods, const wchar_t* name) {
  for (const ModuleInfo& m : mods) {
    if (_wcsicmp(m.name.c_str(), name) == 0) return &m;
  }
  return nullptr;
}

// 解析模块导出表。kernel32 的 CreateFileW 在部分系统上是指向 kernelbase 的
// 跳转桩，所以两个模块都要查。
void* find_export(uint8_t* base, const char* name) {
  if (!base) return nullptr;
  auto* dos = (IMAGE_DOS_HEADER*)base;
  if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
  auto* nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
  if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;

  const IMAGE_DATA_DIRECTORY& dir =
      nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
  if (dir.VirtualAddress == 0 || dir.Size == 0) return nullptr;

  auto* exp = (IMAGE_EXPORT_DIRECTORY*)(base + dir.VirtualAddress);
  auto* names = (uint32_t*)(base + exp->AddressOfNames);
  auto* ordinals = (uint16_t*)(base + exp->AddressOfNameOrdinals);
  auto* functions = (uint32_t*)(base + exp->AddressOfFunctions);

  for (uint32_t i = 0; i < exp->NumberOfNames; i++) {
    const char* fn = (const char*)(base + names[i]);
    if (strcmp(fn, name) != 0) continue;
    uint32_t rva = functions[ordinals[i]];
    // 转发导出（RVA 落在导出节内）在这里用不到，直接忽略。
    if (rva >= dir.VirtualAddress && rva < dir.VirtualAddress + dir.Size) return nullptr;
    return base + rva;
  }
  return nullptr;
}

// 判断宿主打开的路径是不是语言文件。接受三种写法：
//   完整路径、\\?\ 前缀、以及相对于工作目录的 data\text\english.txt。
bool is_target(const wchar_t* name) {
  if (!name || !name[0]) return false;

  wchar_t norm[MAX_PATH * 2];
  size_t i = 0;
  const wchar_t* p = name;
  if (p[0] == L'\\' && p[1] == L'\\' && p[2] == L'?' && p[3] == L'\\') p += 4;
  if (p[0] == L'\\' && p[1] == L'?' && p[2] == L'\\') p += 3;
  for (; *p && i + 1 < MAX_PATH * 2; p++) {
    norm[i++] = (*p == L'/') ? L'\\' : *p;
  }
  norm[i] = 0;

  if (g_target[0] && _wcsicmp(norm, g_target) == 0) return true;

  // 相对路径（宿主按工作目录打开时）：必须以路径分段边界开头。
  static const wchar_t kRel[] = L"data\\text\\english.txt";
  size_t n = wcslen(norm);
  size_t m = wcslen(kRel);
  if (n >= m && _wcsicmp(norm + n - m, kRel) == 0) {
    if (n == m || norm[n - m - 1] == L'\\' || norm[n - m - 1] == L':') return true;
  }
  return false;
}

HANDLE WINAPI hook_CreateFileW(LPCWSTR name, DWORD access, DWORD share,
                               LPSECURITY_ATTRIBUTES sa, DWORD disposition,
                               DWORD flags, HANDLE tmpl) {
  if (g_replacement[0] && is_target(name)) {
    name = g_replacement;
  }
  return g_origW ? g_origW(name, access, share, sa, disposition, flags, tmpl)
                 : INVALID_HANDLE_VALUE;
}

HANDLE WINAPI hook_CreateFileA(LPCSTR name, DWORD access, DWORD share,
                               LPSECURITY_ATTRIBUTES sa, DWORD disposition,
                               DWORD flags, HANDLE tmpl) {
  if (name && g_replacement_a[0] && strstr(name, "english.txt")) {
    wchar_t wide[MAX_PATH * 2];
    MultiByteToWideChar(CP_ACP, 0, name, -1, wide, MAX_PATH * 2);
    if (is_target(wide)) name = g_replacement_a;
  }
  return g_origA ? g_origA(name, access, share, sa, disposition, flags, tmpl)
                 : INVALID_HANDLE_VALUE;
}

bool write_slot(void** slot, void* value) {
  DWORD old = 0;
  if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) return false;
  *slot = value;
  DWORD ignored = 0;
  VirtualProtect(slot, sizeof(void*), old, &ignored);
  return true;
}

void ensure_dir(const wchar_t* filePath) {
  wchar_t dir[MAX_PATH * 2];
  wcscpy_s(dir, MAX_PATH * 2, filePath);
  wchar_t* slash = wcsrchr(dir, L'\\');
  if (!slash) return;
  *slash = 0;
  CreateDirectoryW(dir, nullptr);
}

bool write_replacement_file(const std::vector<uint8_t>& text) {
  ensure_dir(g_replacement);
  HANDLE f = CreateFileW(g_replacement, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;

  bool ok = true;
  size_t done = 0;
  while (done < text.size()) {
    DWORD n = 0;
    DWORD want = (DWORD)(text.size() - done);
    if (!WriteFile(f, text.data() + done, want, &n, nullptr) || n == 0) {
      ok = false;
      break;
    }
    done += n;
  }
  CloseHandle(f);
  return ok;
}

}  // namespace

bool prepare(const std::vector<uint8_t>& text, const wchar_t* hostDir) {
  _snwprintf_s(g_target, MAX_PATH * 2, _TRUNCATE, L"%s\\data\\text\\english.txt", hostDir);

  wchar_t base[MAX_PATH] = {0};
  DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) {
    n = GetEnvironmentVariableW(L"TEMP", base, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
      tbzlog::write("[译文] 找不到可写的临时目录，跳过 english.txt 重定向");
      return false;
    }
  }

  _snwprintf_s(g_replacement, MAX_PATH * 2, _TRUNCATE,
               L"%s\\Toolbag5Chinese\\english.txt", base);
  if (!write_replacement_file(text)) {
    tbzlog::printf("[译文] 写入临时译文失败（错误代码 %lu），跳过 english.txt 重定向",
                   GetLastError());
    g_replacement[0] = 0;
    return false;
  }
  WideCharToMultiByte(CP_ACP, 0, g_replacement, -1, g_replacement_a,
                      MAX_PATH * 2, nullptr, nullptr);

  tbzlog::printf("[译文] 临时译文：%ls（%u 字节）", g_replacement, (unsigned)text.size());
  return true;
}

int install() {
  std::vector<ModuleInfo> mods = loaded_modules();

  const ModuleInfo* k32 = find_module(mods, L"kernel32.dll");
  const ModuleInfo* kbase = find_module(mods, L"kernelbase.dll");
  if (!g_origW && kbase) {
    g_origW = (CreateFileWFn)find_export(kbase->base, "CreateFileW");
    g_origA = (CreateFileAFn)find_export(kbase->base, "CreateFileA");
  }
  if (!g_origW && k32) {
    g_origW = (CreateFileWFn)find_export(k32->base, "CreateFileW");
    g_origA = (CreateFileAFn)find_export(k32->base, "CreateFileA");
  }
  if (!g_kernel32W && k32) {
    g_kernel32W = (CreateFileWFn)find_export(k32->base, "CreateFileW");
    g_kernel32A = (CreateFileAFn)find_export(k32->base, "CreateFileA");
  }
  if (!g_origW) {
    tbzlog::write("[钩子] 取不到 CreateFileW 地址，无法重定向 english.txt");
    return 0;
  }

  int added = 0;
  for (const ModuleInfo& m : mods) {
    auto* dos = (IMAGE_DOS_HEADER*)m.base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) continue;
    auto* nt = (IMAGE_NT_HEADERS*)(m.base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) continue;

    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (dir.VirtualAddress == 0) continue;

    auto* imp = (IMAGE_IMPORT_DESCRIPTOR*)(m.base + dir.VirtualAddress);
    for (; imp->Name; imp++) {
      uint32_t nameRva = imp->Name;
      if (nameRva >= m.size) continue;
      auto* thunk = (IMAGE_THUNK_DATA*)(m.base + (imp->OriginalFirstThunk
                                                       ? imp->OriginalFirstThunk
                                                       : imp->FirstThunk));
      auto* iat = (IMAGE_THUNK_DATA*)(m.base + imp->FirstThunk);
      for (; thunk->u1.AddressOfData; thunk++, iat++) {
        if (thunk->u1.Ordinal & IMAGE_ORDINAL_FLAG) continue;
        auto* byName = (IMAGE_IMPORT_BY_NAME*)(m.base + thunk->u1.AddressOfData);
        void* cur = (void*)iat->u1.Function;

        if (strcmp((const char*)byName->Name, "CreateFileW") == 0) {
          if (cur == (void*)hook_CreateFileW) continue;
          if (cur == (void*)g_origW || cur == (void*)g_kernel32W) {
            if (write_slot((void**)&iat->u1.Function, (void*)hook_CreateFileW)) {
              added++;
              InterlockedIncrement(&g_slots);
            }
          }
        } else if (strcmp((const char*)byName->Name, "CreateFileA") == 0 && g_origA) {
          if (cur == (void*)hook_CreateFileA) continue;
          if (cur == (void*)g_origA || cur == (void*)g_kernel32A) {
            if (write_slot((void**)&iat->u1.Function, (void*)hook_CreateFileA)) {
              added++;
              InterlockedIncrement(&g_slots);
            }
          }
        }
      }
    }
  }

  if (added > 0) tbzlog::printf("[钩子] 新增 %d 个 CreateFile 槽位", added);
  return added;
}

int hooked_slots() { return (int)g_slots; }

const wchar_t* target_path() { return g_target; }
const wchar_t* replacement_path() { return g_replacement; }

}  // namespace redirect
