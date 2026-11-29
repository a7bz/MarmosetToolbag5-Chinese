# 开发说明

本文面向维护者，说明语言包的结构、数据格式、构建与调试方式。

## 总体结构

```
Toolbag5ChineseLauncher.exe   -- 启动 toolbag.exe（挂起）→ 注入 DLL → 恢复线程
Toolbag5ChineseRuntime.dll    -- DllMain 中完成内存补丁与文件读取重定向
Toolbag5Chinese.dat           -- TBZ2 容器：补丁数据 + 译文 + 版本/校验信息
```

三个文件都放在 Toolbag 安装目录（与 `toolbag.exe` 同级）。安装器与绿色版脚本
只负责复制/删除这三个文件，不触碰原程序。

## 启动与注入

`source/launcher.cpp`：

1. 解析命令行：`--english` 跳过注入，`--dll=<路径>` 覆盖运行时路径，
   其余参数原样传给 Toolbag；
2. 如果这次是中文启动，先把用户 profile 里的工作区标签临时改成中文
   （见下一节），再以 `CREATE_SUSPENDED` 创建 `toolbag.exe`；
3. `VirtualAllocEx` + `WriteProcessMemory` 写入 DLL 路径，`CreateRemoteThread`
   调用 `LoadLibraryW`；
4. 注入成功后 `ResumeThread`；之后启动器保持运行，等 Toolbag 退出再把工作区
   标签改回英文。失败时询问用户是否仍以英文启动。

运行时 DLL 的 DllMain 只做内存读写与文件写入，不调用 `LoadLibrary` /
`GetModuleHandle`（避免 loader lock 死锁），因此可以安全地在恢复线程前完成补丁。

## 顶部工作区标签

Toolbag 的顶部标签不是界面字符串，而是 `%LOCALAPPDATA%\Marmoset Toolbag 5\workspaces`
下的文件名；显示顺序来自同目录 `prefs.txt` 的 `workspaceOrder`。因此内存补丁改不到。

`source/launcher.cpp` 在启动前按下面的步骤处理，退出后原样恢复：

1. 把 5 个内置工作区文件 `Animate/Classic/Render/Setup/Texture.json` 改名为
   `动画/经典/渲染/设置/纹理.json`（已存在的中文文件不覆盖）；
2. 只改 `prefs.txt` 里 `activeWorkspace` 与 `workspaceOrder` 两个键的工作区名；
   若缺少 `workspaceBar` 键则补上 `workspaceBar 1`（缺少它时 Toolbag 会忽略顺序）；
3. 全新 profile（没有 `prefs.txt`）时，从安装目录 `data\workspace\*.json` 复制
   内置布局并写入最小 prefs，第一次启动就能显示中文标签；
4. Toolbag 退出后把文件名和 prefs 改回英文，用户配置不留下汉化痕迹；
   `--english` 启动只做恢复，不注入。

只有检测到真实安装（安装目录存在 `data\workspace\Animate.json` 与
`data\text\english.txt`）才会动 profile；自测用的假宿主不会影响本机 Toolbag。
已有 Toolbag 进程在运行时跳过改名，避免两个实例抢同一批文件。

## 内存补丁

`source/image_patch.cpp`：

- 从 PEB 取宿主镜像基址（`[PEB+0x10]`），解析 DOS/NT 头与节表；
- 对每条补丁，用 `RVA = 节.VirtualAddress + (文件偏移 - 节.PointerToRawData)`
  把文件偏移换算成内存地址；同时保留「文件偏移即 RVA」作为候选；
- 在候选地址上逐字节比较 `old`，匹配才写入 `new`；不匹配计为跳过；
- 槽位长度 = 原字符串 + 紧随其后的 NUL 填充。译文放不下就跳过，绝不越界；
- 译文比原文短时，把剩余槽位清零，避免残留旧字符；
- `len_edits` 里记录的是「字符串长度立即数」的文件偏移：核对旧值后写入新值，
  确保变长的中文不会被按旧长度截断。

所有跳过的条目只会让对应文本保持英文，不会影响程序运行；日志会汇总
「已替换 / 跳过」的数量，便于判断版本是否匹配。

## english.txt 重定向

`source/file_redirect.cpp`：

- 解析 PEB 模块链表与导出表，取得 `CreateFileW/CreateFileA` 的真实地址
  （Windows 10/11 上通常位于 `kernelbase.dll`）；
- 遍历所有已加载模块的 IAT，把指向 `CreateFileW/CreateFileA` 的槽位改成钩子；
  后台线程在启动后 15 秒内反复补装，覆盖稍后加载的模块；
- 钩子只对路径以 `data\text\english.txt` 结尾（或等于安装目录下的完整路径）
  的打开请求生效，其余文件原样放行；
- 译文写入 `%LOCALAPPDATA%\Toolbag5Chinese\english.txt`，因此不需要写安装目录。

DLL 使用 `/guard:cf` 编译：Toolbag 开启了 Control Flow Guard，钩子函数必须
是合法的间接调用目标，否则宿主会在第一次调用时终止进程。

## 数据格式（Toolbag5Chinese.dat）

小端，`source/payload.cpp` 与 `tools/build_release.py` 必须保持一致：

```
"TBZ2"
int32  N
N × { int32 fileOffset
      int32 oldLen + old
      int32 newLen + new }
int32  textLen + english.txt 全文（UTF-8）
int32  verLen  + 版本字符串（如 "5.0.3.2"）
int32  exeSize
int32  32 + 原版 exe 的 SHA-256
int32  32 + 原版/目标 english.txt 的 SHA-256
int32  M
M × { int32 fileOffset, int32 oldValue, int32 newValue }
```

`dist/patch.json` 保存同样的内容（base64 编码的 old/new），由
`tools/build_release.py` 序列化。构建时会做一次完整的往返校验，格式错误无法发布。

## 构建

```
python tools/check_data.py
python tools/build_release.py
```

`build_release.py` 依次执行：

1. `source/build.bat` 编译 DLL 与启动器（输出 `build/out`）；
2. 把 `dist/patch.json` + `dist/english.txt` 打包为 `dist/Toolbag5Chinese.dat`；
3. 用 Roslyn `csc` 编译 `installer/Setup.cs`，三个载荷文件作为嵌入资源；
4. 调用 `tools/package.py` 生成 `release/`。

`source/build.bat` 通过 `vswhere` 查找 `vcvars64.bat`，也支持在
「x64 Native Tools Command Prompt」中直接运行。CI 使用的 `windows-latest`
自带 C++ 工具链。

## 没有 Toolbag 时如何自测

可以写一个最小宿主程序验证注入链路：

- 在 `.rdata` 放一个唯一字符串，用假的 `TBZ2` 数据替换它；
- 打开 `data\text\english.txt` 并打印内容；
- 把宿主改名为 `toolbag.exe`，与三个载荷文件放同一目录，运行启动器。

预期结果：字符串被替换、english.txt 读到重定向后的译文、日志显示钩子槽位数量。
用真实 `Toolbag5Chinese.dat` 测试时补丁会全部跳过（偏移不匹配），这正好验证了
「版本不符只跳过、不崩溃」的行为。

注意：启动器会等待宿主退出后再返回；假宿主目录没有 `data\workspace` 与
`data\text\english.txt`，因此不会改动本机 Toolbag 的 profile。

## 适配新的 Toolbag 版本

1. 用新版 `toolbag.exe` 重新生成 `dist/patch.json`（偏移、原字节、新字节、
   `len_edits`、`exe_size`、两个 SHA-256、`app_version`）；
2. 确认 `dist/english.txt` 与新的 `text_sha256_new` 一致；
3. 运行 `python tools/check_data.py` 检查重叠、越界与长度常量；
4. 更新 `installer/Setup.cs` 中的 `SupportedBuild` 与 README 的适用版本；
5. 重新构建并按上面的自测流程验证。

## 调试

- 运行时日志：安装目录下 `Toolbag5ChineseRuntime.log`（UTF-8）；
- 安装器日志：`C:\ProgramData\Toolbag5Chinese\setup.log`；
- 启动器注入失败会弹窗说明原因，不会静默以英文启动。
