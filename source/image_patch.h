// 在宿主进程的内存镜像里应用补丁。
//
// 汉化数据里的偏移都是**文件内偏移**（构建补丁时按工具扫描 exe 文件得到），
// 运行时镜像的地址布局可能与之不同（.rdata 等节的 VirtualAddress 与
// PointerToRawData 通常不等），所以要按 PE 节表换算：
//
//     RVA = 节.VirtualAddress + (文件偏移 - 节.PointerToRawData)
//
// 为了不依赖任何外部库，这里直接读宿主的 PE 头。每一处改动写入前都会先比对
// 原字节：对不上就跳过该条，所以即使换了版本也只是「少翻译几句」，
// 不会把程序改坏。
#pragma once

#include "payload.h"

namespace imgpatch {

struct Result {
  int applied = 0;       // 成功替换的字符串
  int skipped = 0;       // 原字节对不上而跳过的字符串
  int edits = 0;         // 成功改写的长度常量
  int skippedEdits = 0;  // 原值对不上而跳过的长度常量
  bool mapped = false;   // 是否按节表换算成功（false 说明节表异常）
  void* base = nullptr;  // 宿主镜像基址
};

// 取宿主（主程序）镜像基址；取不到返回 nullptr。
void* host_image_base();

Result apply(const Payload& payload);

}  // namespace imgpatch
