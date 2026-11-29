// Toolbag5ChineseRuntime.dll
//
// 生命周期：
//   1. 启动器以挂起方式创建 toolbag.exe，注入本 DLL，再恢复运行；
//   2. DllMain 里在**任何界面代码执行之前**完成两件事：
//        · 把 exe 内存镜像里的界面字符串换成中文（含长度常量）；
//        · 把 data/text/english.txt 的读取重定向到补丁自带译文；
//   3. 再起一个后台线程，在启动阶段反复补装 IAT 钩子，覆盖宿主稍后加载的模块。
//
// 为什么不在 DllMain 里调用 LoadLibrary / GetModuleHandle：DllMain 处于 loader lock，
// 这些调用会在宿主的加载器状态上打转。模块列表与导出表都直接从 PEB 读，
// 只做内存读写，所以放在 DllMain 里是安全的，而且能保证早于界面初始化。
#include <windows.h>

#include <string>

#include "file_redirect.h"
#include "image_patch.h"
#include "log.h"
#include "payload.h"

namespace {

constexpr wchar_t kDataFile[] = L"Toolbag5Chinese.dat";
constexpr wchar_t kLogFile[] = L"Toolbag5ChineseRuntime.log";

HMODULE g_self = nullptr;
Payload g_payload;
bool g_redirect_ready = false;

void self_dir(wchar_t* out, DWORD cap) {
  out[0] = 0;
  if (!GetModuleFileNameW(g_self, out, cap)) return;
  wchar_t* slash = wcsrchr(out, L'\\');
  if (slash) *slash = 0;
}

// 启动阶段宿主会陆续加载模块，每个模块都有自己的 IAT。
// 持续补装一段时间即可覆盖；已经改过的槽位会被跳过。
DWORD WINAPI rehook_worker(LPVOID) {
  for (int i = 0; i < 60; i++) {
    Sleep(250);
    if (g_redirect_ready) redirect::install();
  }
  return 0;
}

void start() {
  wchar_t dir[MAX_PATH];
  self_dir(dir, MAX_PATH);

  tbzlog::open(dir);
  tbzlog::write("=== Marmoset Toolbag 5 中文补丁运行时 ===");
  tbzlog::printf("DLL 目录: %ls", dir);

  wchar_t dataPath[MAX_PATH];
  _snwprintf_s(dataPath, MAX_PATH, _TRUNCATE, L"%s\\%s", dir, kDataFile);

  std::string err;
  if (!g_payload.load(dataPath, &err)) {
    tbzlog::printf("补丁数据加载失败：%s", err.c_str());
    tbzlog::write("界面保持英文。请确认 Toolbag5Chinese.dat 与 DLL 在同一目录且完整。");
    return;
  }
  tbzlog::printf("补丁数据：%s，%u 处文本，%u 处长度常量，译文 %u 字节",
                 g_payload.version.c_str(), (unsigned)g_payload.patches.size(),
                 (unsigned)g_payload.edits.size(), (unsigned)g_payload.text.size());

  // 1) 内存补丁：必须早于宿主 UI 初始化。
  imgpatch::apply(g_payload);

  // 2) english.txt 重定向：译文先落到用户目录，再钩住文件打开。
  if (redirect::prepare(g_payload.text, dir)) {
    g_redirect_ready = true;
    redirect::install();
    tbzlog::printf("[钩子] 已改写 %d 个槽位（目标 %ls）", redirect::hooked_slots(),
                   redirect::target_path());
    if (redirect::hooked_slots() == 0) {
      tbzlog::write("[钩子] 没有找到可改写的 CreateFile 槽位："
                    "tooltip/标签文本可能保持英文，界面本身不受影响。");
    }
  }

  HANDLE th = CreateThread(nullptr, 0, rehook_worker, nullptr, 0, nullptr);
  if (th) CloseHandle(th);
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    g_self = inst;
    DisableThreadLibraryCalls(inst);
    start();
  } else if (reason == DLL_PROCESS_DETACH) {
    tbzlog::close();
  }
  return TRUE;
}
