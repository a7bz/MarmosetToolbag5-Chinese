// Toolbag5ChineseLauncher.exe
//
// 职责：以挂起方式启动 toolbag.exe，注入同目录的 Toolbag5ChineseRuntime.dll，
// 再恢复运行。原程序文件一个字节都不改，卸载只需删除新增的文件。
//
// 可选参数：
//   --english        不注入，直接以英文启动（用于临时切换）
//   --dll=<路径>     指定别的注入目标（维护者调试用，不传给宿主）
//
// 注入失败时不会静默继续：明确提示原因，并询问是否用英文启动。
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <string>

namespace {

constexpr wchar_t kHostExe[] = L"toolbag.exe";
constexpr wchar_t kRuntimeDll[] = L"Toolbag5ChineseRuntime.dll";
constexpr wchar_t kDataFile[] = L"Toolbag5Chinese.dat";

// ---------------------------------------------------------------------------
// 顶部工作区标签
//
// Toolbag 的工作区标签直接取自 %LOCALAPPDATA%\Marmoset Toolbag 5\workspaces
// 下的文件名，顺序来自 prefs.txt 的 workspaceOrder。为了不改动用户数据，
// 启动前把内置的 5 个工作区临时改成中文名，退出后再改回英文。
// ---------------------------------------------------------------------------

struct WorkspaceName {
  const wchar_t* en;
  const wchar_t* zh;
};

const WorkspaceName kWorkspaceNames[] = {
    {L"Animate", L"动画"},
    {L"Classic", L"经典"},
    {L"Render", L"渲染"},
    {L"Setup", L"设置"},
    {L"Texture", L"纹理"},
};

struct Options {
  bool ok = false;
  bool english = false;
  wchar_t exe[MAX_PATH] = {0};
  wchar_t dll[MAX_PATH] = {0};
  wchar_t workdir[MAX_PATH] = {0};
  std::wstring args;
};

void fail(const wchar_t* msg, DWORD err) {
  wchar_t buf[1024];
  if (err) {
    _snwprintf_s(buf, 1024, _TRUNCATE, L"%s\n\n错误代码: %lu", msg, err);
  } else {
    wcscpy_s(buf, 1024, msg);
  }
  MessageBoxW(nullptr, buf, L"Toolbag 5 中文版 启动失败", MB_ICONERROR | MB_OK);
}

bool file_exists(const wchar_t* path) {
  DWORD attr = GetFileAttributesW(path);
  return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring join_path(const std::wstring& dir, const std::wstring& name) {
  std::wstring path = dir;
  if (!path.empty() && path.back() != L'\\') path += L'\\';
  path += name;
  return path;
}

std::wstring env_var(const wchar_t* name) {
  DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
  if (size == 0) return {};
  std::wstring value(size, L'\0');
  DWORD got = GetEnvironmentVariableW(name, &value[0], size);
  value.resize(got);
  return value;
}

std::string to_utf8(const std::wstring& text) {
  if (text.empty()) return {};
  int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                                 nullptr, 0, nullptr, nullptr);
  if (size <= 0) return {};
  std::string out(static_cast<size_t>(size), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                      &out[0], size, nullptr, nullptr);
  return out;
}

bool read_file(const std::wstring& path, std::string* out) {
  HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER size{};
  bool ok = GetFileSizeEx(file, &size) && size.QuadPart <= (16LL << 20);
  out->clear();
  if (ok && size.QuadPart > 0) {
    out->resize(static_cast<size_t>(size.QuadPart));
    DWORD read = 0;
    ok = ReadFile(file, &(*out)[0], static_cast<DWORD>(out->size()), &read, nullptr) &&
         read == out->size();
  }
  CloseHandle(file);
  return ok;
}

bool write_file(const std::wstring& path, const std::string& data) {
  HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;
  bool ok = true;
  size_t offset = 0;
  while (ok && offset < data.size()) {
    DWORD written = 0;
    DWORD chunk = static_cast<DWORD>(data.size() - offset);
    ok = WriteFile(file, data.data() + offset, chunk, &written, nullptr) && written > 0;
    offset += written;
  }
  CloseHandle(file);
  return ok;
}

// 在 prefs.txt 里只改 activeWorkspace / workspaceOrder 两个键的工作区名。
bool remap_prefs(std::string& text, bool to_chinese) {
  std::string out;
  out.reserve(text.size() + 64);
  bool changed = false;
  size_t pos = 0;
  while (pos < text.size()) {
    size_t nl = text.find('\n', pos);
    size_t end = (nl == std::string::npos) ? text.size() : nl + 1;
    std::string line = text.substr(pos, end - pos);
    std::string body = line;
    std::string eol;
    if (!body.empty() && body.back() == '\n') {
      eol = "\n";
      body.pop_back();
    }
    if (!body.empty() && body.back() == '\r') {
      eol = "\r" + eol;
      body.pop_back();
    }

    std::string mapped = body;
    const char* active = "activeWorkspace ";
    const char* order = "workspaceOrder ";
    if (body.rfind(active, 0) == 0) {
      std::string value = body.substr(std::char_traits<char>::length(active));
      for (const auto& item : kWorkspaceNames) {
        const std::string en = to_utf8(item.en);
        const std::string zh = to_utf8(item.zh);
        if (to_chinese ? value == en : value == zh) {
          value = to_chinese ? zh : en;
          mapped = std::string(active) + value;
          break;
        }
      }
    } else if (body.rfind(order, 0) == 0) {
      const std::string value = body.substr(std::char_traits<char>::length(order));
      std::string result;
      bool any = false;
      size_t start = 0;
      while (start <= value.size()) {
        size_t semi = value.find(';', start);
        std::string token = value.substr(
            start, semi == std::string::npos ? std::string::npos : semi - start);
        for (const auto& item : kWorkspaceNames) {
          const std::string en = to_utf8(item.en);
          const std::string zh = to_utf8(item.zh);
          if (to_chinese ? token == en : token == zh) {
            token = to_chinese ? zh : en;
            any = true;
            break;
          }
        }
        result += token;
        if (semi == std::string::npos) break;
        result += ';';
        start = semi + 1;
      }
      if (any) mapped = std::string(order) + result;
    }

    if (mapped != body) changed = true;
    out += mapped;
    out += eol;
    pos = end;
  }
  if (changed) text.swap(out);
  return changed;
}

bool has_pref_key(const std::string& text, const char* key) {
  const size_t key_len = std::char_traits<char>::length(key);
  size_t pos = 0;
  while (pos < text.size()) {
    size_t nl = text.find('\n', pos);
    size_t end = (nl == std::string::npos) ? text.size() : nl;
    size_t len = end - pos;
    if (len > key_len && text.compare(pos, key_len, key) == 0 &&
        text[pos + key_len] == ' ') {
      return true;
    }
    pos = (nl == std::string::npos) ? text.size() : nl + 1;
  }
  return false;
}

void append_pref_line(std::string& text, const std::string& line) {
  const std::string eol = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
  if (!text.empty() && text.back() != '\n') text += eol;
  text += line;
  text += eol;
}

std::wstring profile_dir() {
  const std::wstring local = env_var(L"LOCALAPPDATA");
  if (local.empty()) return {};
  return join_path(local, L"Marmoset Toolbag 5");
}

// 把 profile 里的内置工作区改成中文：重命名文件、同步 prefs、必要时补默认。
void localize_workspaces(const std::wstring& workdir) {
  const std::wstring profile = profile_dir();
  if (profile.empty()) return;
  const std::wstring dir = join_path(profile, L"workspaces");
  const std::wstring prefs = join_path(profile, L"prefs.txt");
  CreateDirectoryW(profile.c_str(), nullptr);
  CreateDirectoryW(dir.c_str(), nullptr);

  for (const auto& item : kWorkspaceNames) {
    const std::wstring en = join_path(dir, std::wstring(item.en) + L".json");
    const std::wstring zh = join_path(dir, std::wstring(item.zh) + L".json");
    if (file_exists(zh.c_str())) continue;
    if (file_exists(en.c_str())) {
      MoveFileExW(en.c_str(), zh.c_str(), MOVEFILE_REPLACE_EXISTING);
      continue;
    }
    // 首次运行还没有 profile：从安装目录复制内置布局。
    const std::wstring src =
        join_path(join_path(workdir, L"data"),
                  std::wstring(L"workspace\\") + item.en + L".json");
    if (file_exists(src.c_str())) CopyFileW(src.c_str(), zh.c_str(), TRUE);
  }

  const std::string crlf = "\r\n";
  std::string text;
  if (!read_file(prefs, &text)) {
    std::string seed = "activeWorkspace " + to_utf8(kWorkspaceNames[0].zh) + crlf;
    seed += "workspaceOrder ";
    for (const auto& item : kWorkspaceNames) seed += to_utf8(item.zh) + ";";
    seed += crlf;
    seed += "workspaceBar 1" + crlf;
    write_file(prefs, seed);
    return;
  }

  bool changed = remap_prefs(text, true);
  if (!has_pref_key(text, "workspaceBar")) {
    append_pref_line(text, "workspaceBar 1");
    changed = true;
  }
  if (changed) write_file(prefs, text);
}

// Toolbag 退出后把工作区名恢复成英文，profile 不留下汉化痕迹。
void restore_workspaces() {
  const std::wstring profile = profile_dir();
  if (profile.empty()) return;
  const std::wstring dir = join_path(profile, L"workspaces");
  for (const auto& item : kWorkspaceNames) {
    const std::wstring en = join_path(dir, std::wstring(item.en) + L".json");
    const std::wstring zh = join_path(dir, std::wstring(item.zh) + L".json");
    if (file_exists(zh.c_str()) && !file_exists(en.c_str())) {
      MoveFileExW(zh.c_str(), en.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
  }
  const std::wstring prefs = join_path(profile, L"prefs.txt");
  std::string text;
  if (read_file(prefs, &text) && remap_prefs(text, false)) write_file(prefs, text);
}

// 托盘/单实例场景：已经有 Toolbag 在跑时不要动 profile，避免改名冲突。
bool toolbag_running() {
  HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snapshot == INVALID_HANDLE_VALUE) return false;
  PROCESSENTRY32W entry{};
  entry.dwSize = sizeof(entry);
  bool found = false;
  if (Process32FirstW(snapshot, &entry)) {
    do {
      if (_wcsicmp(entry.szExeFile, kHostExe) == 0) {
        found = true;
        break;
      }
    } while (Process32NextW(snapshot, &entry));
  }
  CloseHandle(snapshot);
  return found;
}

bool is_real_install(const std::wstring& workdir) {
  const std::wstring layout =
      join_path(join_path(workdir, L"data"), L"workspace\\Animate.json");
  const std::wstring text =
      join_path(join_path(workdir, L"data"), L"text\\english.txt");
  return file_exists(layout.c_str()) && file_exists(text.c_str());
}

// 支持两种布局：
//   A. 与 toolbag.exe 同目录（安装器采用）
//   B. ChineseLauncher\ 子目录，宿主在上一级
Options resolve() {
  Options o;
  wchar_t self[MAX_PATH];
  if (!GetModuleFileNameW(nullptr, self, MAX_PATH)) return o;

  wchar_t* slash = wcsrchr(self, L'\\');
  if (!slash) return o;
  *slash = 0;
  wcscpy_s(o.workdir, MAX_PATH, self);

  wchar_t candidate[MAX_PATH];
  _snwprintf_s(candidate, MAX_PATH, _TRUNCATE, L"%s\\%s", self, kHostExe);
  if (file_exists(candidate)) {
    wcscpy_s(o.exe, MAX_PATH, candidate);
    wcscpy_s(o.workdir, MAX_PATH, self);
  } else {
    wchar_t parent[MAX_PATH];
    wcscpy_s(parent, MAX_PATH, self);
    wchar_t* p = wcsrchr(parent, L'\\');
    if (p) *p = 0;
    _snwprintf_s(candidate, MAX_PATH, _TRUNCATE, L"%s\\%s", parent, kHostExe);
    if (!file_exists(candidate)) return o;
    wcscpy_s(o.exe, MAX_PATH, candidate);
    wcscpy_s(o.workdir, MAX_PATH, parent);
  }

  const wchar_t* dll_override = nullptr;
  std::wstring passthrough;

  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  if (argv) {
    for (int i = 1; i < argc; i++) {
      const wchar_t* a = argv[i];
      if (wcsncmp(a, L"--dll=", 6) == 0) {
        dll_override = a + 6;
        continue;
      }
      if (_wcsicmp(a, L"--english") == 0) {
        o.english = true;
        continue;
      }
      if (!passthrough.empty()) passthrough += L' ';
      bool quote = wcschr(a, L' ') != nullptr;
      if (quote) passthrough += L'"';
      passthrough += a;
      if (quote) passthrough += L'"';
    }
    o.args = passthrough;
    if (dll_override) wcscpy_s(o.dll, MAX_PATH, dll_override);
    LocalFree(argv);
  }

  if (!o.dll[0]) {
    _snwprintf_s(o.dll, MAX_PATH, _TRUNCATE, L"%s\\%s", self, kRuntimeDll);
  }

  // 英文模式或缺少运行时都允许启动，只是没有汉化。
  if (o.english) {
    o.ok = true;
    return o;
  }
  if (!file_exists(o.dll)) return o;

  wchar_t data[MAX_PATH];
  _snwprintf_s(data, MAX_PATH, _TRUNCATE, L"%s\\%s", self, kDataFile);
  if (!file_exists(data)) return o;

  o.ok = true;
  return o;
}

// 注入：远程线程调用 LoadLibraryW
bool inject(HANDLE proc, const wchar_t* dll) {
  SIZE_T bytes = (wcslen(dll) + 1) * sizeof(wchar_t);
  void* remote = VirtualAllocEx(proc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
  if (!remote) return false;

  bool ok = false;
  if (WriteProcessMemory(proc, remote, dll, bytes, nullptr)) {
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    auto load = (LPTHREAD_START_ROUTINE)GetProcAddress(k32, "LoadLibraryW");
    HANDLE th = CreateRemoteThread(proc, nullptr, 0, load, remote, 0, nullptr);
    if (th) {
      DWORD wait = WaitForSingleObject(th, 30000);
      DWORD code = 0;
      GetExitCodeThread(th, &code);
      CloseHandle(th);
      ok = wait == WAIT_OBJECT_0 && code != 0;
    }
  }
  VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
  return ok;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
  Options o = resolve();
  if (!o.ok) {
    fail(L"找不到 toolbag.exe、Toolbag5ChineseRuntime.dll 或 Toolbag5Chinese.dat。\n\n"
         L"请把本程序放在 Marmoset Toolbag 5 安装目录中（与 toolbag.exe 同目录），"
         L"或放在该目录的 ChineseLauncher 子目录里。", 0);
    return 2;
  }

  // 只有真实安装才碰用户 profile；自测用的假宿主不会留下痕迹。
  // 已有 Toolbag 在运行时也不动 profile，避免和正在运行的实例抢文件。
  const bool real_install = is_real_install(o.workdir);
  bool manage_profile = false;
  if (real_install && !toolbag_running()) {
    if (o.english) {
      restore_workspaces();
    } else {
      manage_profile = true;
      localize_workspaces(o.workdir);
    }
  }

  std::wstring cmd = L"\"";
  cmd += o.exe;
  cmd += L"\"";
  if (!o.args.empty()) {
    cmd += L' ';
    cmd += o.args;
  }

  STARTUPINFOW si = {sizeof(si)};
  PROCESS_INFORMATION pi = {0};

  // CREATE_SUSPENDED：宿主还没执行第一条指令就被注入，
  // 保证内存补丁和文件重定向都早于界面初始化。
  if (!CreateProcessW(o.exe, cmd.empty() ? nullptr : &cmd[0], nullptr, nullptr, FALSE,
                      CREATE_SUSPENDED, nullptr, o.workdir, &si, &pi)) {
    if (manage_profile) restore_workspaces();
    fail(L"无法启动 toolbag.exe。请确认 Toolbag 已正常安装，"
         L"并检查安全软件是否拦截。", GetLastError());
    return 1;
  }

  if (!o.english) {
    if (!inject(pi.hProcess, o.dll)) {
      int choice = MessageBoxW(nullptr,
          L"汉化运行时加载失败，界面将以英文启动。\n\n"
          L"可能原因：\n"
          L"  · 安全软件拦截了 Toolbag5ChineseRuntime.dll\n"
          L"  · 文件缺失或损坏\n\n"
          L"是否仍要启动 Toolbag？",
          L"Toolbag 5 中文版", MB_ICONWARNING | MB_YESNO);
      if (choice != IDYES) {
        TerminateProcess(pi.hProcess, 1);
        if (manage_profile) restore_workspaces();
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return 1;
      }
      // 以英文启动时把工作区标签也恢复成英文。
      if (manage_profile) {
        restore_workspaces();
        manage_profile = false;
      }
    }
  }

  ResumeThread(pi.hThread);
  CloseHandle(pi.hThread);
  if (manage_profile) {
    // 标签改名只在本次运行期间生效；Toolbag 退出后恢复，profile 不留痕迹。
    WaitForSingleObject(pi.hProcess, INFINITE);
    if (!toolbag_running()) restore_workspaces();
  }
  CloseHandle(pi.hProcess);
  return 0;
}
