# Marmoset Toolbag 5 简体中文语言包

Marmoset Toolbag 5 的简体中文界面语言包。汉化覆盖菜单、面板标题、按钮、下拉选项、
工具提示与说明文字。

- 适用版本：**5.0.3.2（build 5032）**
- **不修改 `toolbag.exe`，也不修改 `data\text\english.txt`**
- 界面字体使用软件自带的 `notosans_chinese.slug`，无需安装额外中文字体
- 卸载只需删除语言包新增的 3 个文件，Toolbag 立即恢复英文

## 下载

到 [Releases](../../releases) 页面下载最新版本：

| 文件 | 说明 |
| --- | --- |
| `Toolbag5-Chinese-Patch-*.exe` | 标准安装包，自动检测安装目录，支持静默安装 |
| `Toolbag5-Chinese-Patch-*-Portable.zip` | 免安装绿色版，解压后运行 `安装.bat` |
| `README-zh.txt` | 使用说明 |

> 发布资产使用 ASCII 文件名（GitHub 会清空中文文件名），下载后可按需自行改名。

## 使用

### 安装包版

双击安装包，按提示选择 Toolbag 5 安装目录。静默安装：

```
Toolbag5-Chinese-Patch-*.exe /S
Toolbag5-Chinese-Patch-*.exe /S /dir="D:\Program Files\Marmoset\Toolbag 5"
```

安装完成后用桌面上的 **「Toolbag 5 中文版」** 启动。
直接双击 `toolbag.exe` 仍然是英文界面 —— 这是正常的，原程序没有被改动。

卸载：

```
Toolbag5-Chinese-Patch-*.exe /uninstall
```

也可以在「设置 → 应用」中找到本语言包并卸载。

安装日志：`C:\ProgramData\Toolbag5Chinese\setup.log`

### 绿色版

把 `Portable.zip` 解压到任意位置（不要解压进安装目录），运行 `安装.bat`，
脚本会自动查找 Toolbag 安装目录，找不到时可以手动粘贴路径。

```
安装.bat          安装语言包
卸载.bat          移除语言包，恢复英文
查看状态.bat      显示安装位置、文件与运行日志
创建快捷方式.bat  重建桌面快捷方式
```

绿色版不写注册表，只往安装目录新增 3 个文件和一个 `chinese_patch.json` 状态文件。

## 实现原理

语言包采用**启动器 + 运行时注入**，所有修改都只发生在内存里：

1. `Toolbag5ChineseLauncher.exe` 以挂起方式（`CREATE_SUSPENDED`）启动 `toolbag.exe`；
2. 启动器把 `Toolbag5ChineseRuntime.dll` 注入进程，再恢复主线程；
3. 运行时在 DllMain 中、界面初始化之前完成两件事：
   - 按 PE 节表把补丁里的文件偏移换算成内存地址，逐条核对原字节后替换界面文字，
     并同步改写调用点的字符串长度常量（否则较长的中文会被截断）；
   - 改写 IAT 里的 `CreateFileW/CreateFileA`，把对 `data\text\english.txt` 的读取
     重定向到 `%LOCALAPPDATA%\Toolbag5Chinese\english.txt`（译文由语言包生成）。
4. 顶部工作区标签不是界面字符串，而是 `workspaces` 目录下的文件名。启动器会在
   Toolbag 运行期间把内置工作区显示为「动画 / 经典 / 渲染 / 设置 / 纹理」，
   Toolbag 退出后自动恢复英文文件名，因此用户配置不会留下改动。

原程序文件始终是原版，因此：

- Toolbag 更新/校验看到的仍是原始文件；
- 卸载后不存在「残留汉化」的问题；
- 版本不匹配时只会跳过未匹配的字符串（界面部分英文），不会崩溃或写坏程序。

## 已知限制

- 必须通过「Toolbag 5 中文版」快捷方式或 `Toolbag5ChineseLauncher.exe` 启动；
  直接运行 `toolbag.exe` 是英文界面。
- 顶部工作区标签只在通过启动器运行时显示中文，Toolbag 关闭后会恢复英文；
  用户自己新建或改名的 workspace 不会被改名。
- 由系统对话框或第三方组件绘制的文本不受影响。
- 少数通过 `GetProcAddress` 动态获取 `CreateFileW` 的模块可能绕过重定向，
  这类文本会保持英文；界面主体不受影响。

排错时查看安装目录下的 `Toolbag5ChineseRuntime.log`：

- `补丁数据加载失败` → `Toolbag5Chinese.dat` 缺失或损坏；
- `有跳过项` → 当前 Toolbag 版本与语言包不一致，未匹配的文本保持英文。

## 仓库结构

```
source/        C++ 启动器与运行时 DLL（MSVC）
installer/     C# 安装/卸载程序（Setup.cs、图标、manifest）
green/         绿色版脚本（batch + PowerShell）
tools/         构建与校验脚本（Python）
work/          翻译源码（*.zh.json）与长度策略（lenfix.json）
dist/          编译后的补丁数据（patch.json）与译文（english.txt）
backup/        原版 english.txt 基线，用于重建译文
docs/          开发说明（数据格式、注入原理、适配新版本）
```

`dist/patch.json` 是编译产物，但它只包含补丁数据（偏移、原字节、新字节、长度常量），
不包含 Marmoset 的任何二进制文件。发布工作流直接用它打包，因此 CI 不需要游戏本体。

## 构建

需要：

- Visual Studio 2022+，勾选「使用 C++ 的桌面开发」
- .NET Framework 4.8 参考程序集与 Roslyn `csc`
- Python 3.10+

```
python tools/check_data.py      # 校验补丁数据自洽
python tools/build_release.py   # 编译 C++、打包数据、生成安装包与绿色版
```

产出：

- `dist/Toolbag5_汉化补丁.exe`（安装包）
- `release/`（安装包、绿色版 zip、使用说明）

`tools/build_release.py` 会用 `vswhere` 定位 MSVC 与 `csc`；找不到时可用
`CSC_PATH` 指定编译器。更多细节见 [docs/development.md](docs/development.md)。

### 只重建 english.txt

修改 `work/batch_*.zh.json` 后：

```
python tools/build_text.py
```

该脚本以 `backup/english.txt.orig` 为基线，逐行替换译文，保持行数、键名与顺序不变。

## 说明

本项目只分发界面翻译与加载工具，不包含 Marmoset 的任何程序文件。
请先自行安装正版软件。Marmoset 与 Toolbag 是 Marmoset LLC 的商标。
