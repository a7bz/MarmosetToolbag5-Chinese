// 运行日志：只在 DLL 同目录或 %LOCALAPPDATA% 下写一个带大小上限的文本文件。
#pragma once

namespace tbzlog {

// 打开 dir 目录下的日志文件（不可写时回退到 %LOCALAPPDATA%\Toolbag5Chinese）。
void open(const wchar_t* dir);
void close();

void write(const char* line);
void printf(const char* fmt, ...);

// 实际写入的日志路径（打开失败时为空字符串），用于启动失败提示。
const wchar_t* path();

}  // namespace tbzlog
