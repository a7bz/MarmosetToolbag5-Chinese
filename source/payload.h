// 补丁数据（Toolbag5Chinese.dat）的读取。
//
// 文件格式（TBZ2 容器，小端）：
//
//   "TBZ2"
//   int32  补丁数量 N
//   N 条:  int32 文件内偏移
//          int32 原字节长度 + 原字节
//          int32 新字节长度 + 新字节
//   int32  译文长度 + 译文（即汉化后的 data/text/english.txt）
//   int32  版本字符串长度 + 版本（UTF-8）
//   int32  原 exe 大小
//   int32  32 + 原 exe SHA-256
//   int32  32 + 原 english.txt SHA-256
//   int32  长度常量数量 M
//   M 条:  int32 文件内偏移, int32 原值, int32 新值
//
// 偏移都是**文件内偏移**，运行时按 PE 节表换算成内存地址；换算与校验都在
// image_patch.cpp 里完成，校验不过就跳过，绝不会把错误版本改坏。
#pragma once

#include <stdint.h>
#include <string>
#include <vector>

struct Patch {
  uint32_t offset = 0;
  std::vector<uint8_t> oldBytes;
  std::vector<uint8_t> newBytes;
};

struct LenEdit {
  uint32_t offset = 0;
  int32_t oldValue = 0;
  int32_t newValue = 0;
};

struct Payload {
  std::vector<Patch> patches;
  std::vector<LenEdit> edits;
  std::vector<uint8_t> text;  // 汉化后的 english.txt（UTF-8）
  std::string version;
  uint32_t exeSize = 0;
  uint8_t exeSha[32] = {0};
  uint8_t textSha[32] = {0};

  // 读取并解析。失败时返回 false，err 里是中文原因。
  bool load(const wchar_t* path, std::string* err);
};
