#include "image_patch.h"
#include "log.h"

#include <windows.h>
#include <winternl.h>

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <vector>

namespace imgpatch {
namespace {

constexpr uint32_t kPageSize = 0x1000;
constexpr size_t kMaxSlotPadding = 4096;

// x64 的 PEB 偏移：[2] = ImageBaseAddress(0x10)，[3] = Ldr(0x18)。
// 直接取字段而不是用 winternl.h 的 PEB 定义，因为不同 SDK 版本的
// 结构体裁剪程度不同（新 SDK 里已经删掉了 ImageBaseAddress）。
static_assert(sizeof(void*) == 8, "Toolbag 5 is 64-bit only");
void* image_base_of_peb(void* peb) { return ((void**)peb)[2]; }

struct Section {
  uint32_t va;
  uint32_t vsize;
  uint32_t raw;
  uint32_t rawSize;
};

struct Image {
  uint8_t* base = nullptr;
  uint32_t sizeOfImage = 0;
  uint32_t sizeOfHeaders = 0;
  std::vector<Section> sections;

  bool valid() const { return base != nullptr; }
};

bool parse_image(void* base, Image* out) {
  if (!base) return false;
  auto* dos = (IMAGE_DOS_HEADER*)base;
  if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
  auto* nt = (IMAGE_NT_HEADERS*)((uint8_t*)base + dos->e_lfanew);
  if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
  if (nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return false;

  out->base = (uint8_t*)base;
  out->sizeOfImage = nt->OptionalHeader.SizeOfImage;
  out->sizeOfHeaders = nt->OptionalHeader.SizeOfHeaders;
  auto* sec = IMAGE_FIRST_SECTION(nt);
  for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; i++) {
    Section s;
    s.va = sec[i].VirtualAddress;
    s.vsize = sec[i].Misc.VirtualSize;
    s.raw = sec[i].PointerToRawData;
    s.rawSize = sec[i].SizeOfRawData;
    out->sections.push_back(s);
  }
  return true;
}

// 把文件内偏移换算成镜像内指针。失败返回 nullptr。
uint8_t* map_offset(const Image& img, uint32_t offset) {
  if (offset < img.sizeOfHeaders) return img.base + offset;
  for (const Section& s : img.sections) {
    if (s.rawSize == 0 || offset < s.raw) continue;
    uint32_t delta = offset - s.raw;
    if (delta >= s.rawSize) continue;
    uint64_t rva = (uint64_t)s.va + delta;
    if (rva >= img.sizeOfImage) return nullptr;
    return img.base + rva;
  }
  return nullptr;
}

// 少数链接方式下节的 VirtualAddress 与 PointerToRawData 相等，此时文件偏移
// 本身就是 RVA。保留这条候选，避免因为节表信息不典型而整批跳过。
uint8_t* identity_offset(const Image& img, uint32_t offset) {
  if (offset >= img.sizeOfImage) return nullptr;
  return img.base + offset;
}

bool write_memory(void* dst, const void* src, size_t n) {
  if (n == 0) return true;
  uintptr_t start = (uintptr_t)dst & ~(uintptr_t)(kPageSize - 1);
  uintptr_t end = ((uintptr_t)dst + n + kPageSize - 1) & ~(uintptr_t)(kPageSize - 1);
  DWORD old = 0;
  if (!VirtualProtect((void*)start, end - start, PAGE_EXECUTE_READWRITE, &old)) {
    return false;
  }
  memcpy(dst, src, n);
  DWORD ignored = 0;
  VirtualProtect((void*)start, end - start, old, &ignored);
  return true;
}

// 在给定候选地址上找能匹配原字节的那一个。
uint8_t* find_slot(const Image& img, uint32_t offset, const void* expect, size_t n) {
  uint8_t* candidates[2] = {map_offset(img, offset), identity_offset(img, offset)};
  for (uint8_t* c : candidates) {
    if (!c) continue;
    if (memcmp(c, expect, n) == 0) return c;
  }
  return nullptr;
}

}  // namespace

void* host_image_base() {
  auto* peb = (void*)NtCurrentTeb()->ProcessEnvironmentBlock;
  if (!peb) return nullptr;
  return image_base_of_peb(peb);
}

Result apply(const Payload& payload) {
  Result r;
  Image img;
  if (!parse_image(host_image_base(), &img)) {
    tbzlog::write("[补丁] 无法解析宿主 PE 头，跳过内存补丁");
    return r;
  }
  r.base = img.base;
  r.mapped = true;
  tbzlog::printf("[补丁] 镜像基址 %p，大小 0x%X，节数 %u", img.base, img.sizeOfImage,
                 (unsigned)img.sections.size());

  for (const Patch& p : payload.patches) {
    if (p.oldBytes.empty() || p.newBytes.size() + 1 > kMaxSlotPadding) {
      r.skipped++;
      continue;
    }

    uint8_t* slot = find_slot(img, p.offset, p.oldBytes.data(), p.oldBytes.size());
    if (!slot) {
      r.skipped++;
      continue;
    }

    // 槽位 = 字符串本身 + 紧随其后的 NUL 填充；译文必须放得下，
    // 否则会覆盖后面的数据，直接跳过。
    uint8_t* limit = img.base + img.sizeOfImage;
    size_t slotLen = p.oldBytes.size();
    while (slotLen < kMaxSlotPadding && slot + slotLen < limit && slot[slotLen] == 0) slotLen++;
    if (p.newBytes.size() > slotLen) {
      r.skipped++;
      continue;
    }

    if (!write_memory(slot, p.newBytes.data(), p.newBytes.size())) {
      r.skipped++;
      continue;
    }
    if (slotLen > p.newBytes.size()) {
      std::vector<uint8_t> zeros(slotLen - p.newBytes.size(), 0);
      write_memory(slot + p.newBytes.size(), zeros.data(), zeros.size());
    }
    r.applied++;
  }

  // 变长译文还要改写调用点的「编译期长度立即数」，否则界面只显示前几个字。
  for (const LenEdit& e : payload.edits) {
    int32_t oldValue = e.oldValue;
    uint8_t* spot = find_slot(img, e.offset, &oldValue, sizeof(oldValue));
    if (!spot) {
      r.skippedEdits++;
      continue;
    }
    int32_t newValue = e.newValue;
    if (write_memory(spot, &newValue, sizeof(newValue))) {
      r.edits++;
    } else {
      r.skippedEdits++;
    }
  }

  tbzlog::printf("[补丁] 文本 %d/%u 已替换，%d 处跳过；长度常量 %d/%u 已改写，%d 处跳过",
                 r.applied, (unsigned)payload.patches.size(), r.skipped, r.edits,
                 (unsigned)payload.edits.size(), r.skippedEdits);
  if (r.skipped > 0 || r.skippedEdits > 0) {
    tbzlog::write("[补丁] 有跳过项：说明 toolbag.exe 与补丁数据不是同一版本，"
                  "未匹配的部分会保持英文。");
  }
  return r;
}

}  // namespace imgpatch
