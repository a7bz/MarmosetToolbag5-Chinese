// 把宿主对 data/text/english.txt 的读取重定向到补丁自带的译文。
//
// 做法：改写进程内各模块 IAT 里的 CreateFileW / CreateFileA 槽位，
// 命中目标路径时换成临时译文文件，其余路径原样转交原函数。
//
// 为什么不用 inline hook：宿主的 exe 往往带 Control Flow Guard，
// 改写 IAT 只是改数据，配合 /guard:cf 编译本 DLL 就能让钩子函数成为
// 合法的间接调用目标；inline hook 反而更容易和 CFG、HOTPATCH 冲突。
#pragma once

#include <stdint.h>

#include <vector>

namespace redirect {

// 把译文写到 %LOCALAPPDATA%\Toolbag5Chinese\english.txt 并记录目标路径。
// hostDir 是 toolbag.exe 所在目录。
bool prepare(const std::vector<uint8_t>& text, const wchar_t* hostDir);

// 扫描所有已加载模块的导入表，安装/补装钩子。返回本次新增的槽位数。
int install();

// 目前拦截到的槽位总数（用于日志）。
int hooked_slots();

const wchar_t* target_path();
const wchar_t* replacement_path();

}  // namespace redirect
