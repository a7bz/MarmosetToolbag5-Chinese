#include "payload.h"

#include <windows.h>

#include <string.h>

namespace {

constexpr size_t kMaxFile = 64u * 1024 * 1024;
constexpr uint32_t kMaxStringBytes = 1u * 1024 * 1024;

bool read_file(const wchar_t* path, std::vector<uint8_t>* out, std::string* err) {
  HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) {
    *err = "无法打开补丁数据文件（错误代码 " + std::to_string(GetLastError()) + "）";
    return false;
  }

  LARGE_INTEGER size = {0};
  if (!GetFileSizeEx(f, &size) || size.QuadPart <= 0 ||
      (uint64_t)size.QuadPart > kMaxFile) {
    CloseHandle(f);
    *err = "补丁数据文件大小异常";
    return false;
  }

  out->resize((size_t)size.QuadPart);
  size_t got = 0;
  while (got < out->size()) {
    DWORD n = 0;
    DWORD want = (DWORD)(out->size() - got);
    if (!ReadFile(f, out->data() + got, want, &n, nullptr) || n == 0) {
      CloseHandle(f);
      *err = "读取补丁数据失败";
      return false;
    }
    got += n;
  }
  CloseHandle(f);
  return true;
}

struct Reader {
  const uint8_t* p;
  size_t size;
  size_t pos = 0;

  bool need(size_t n) const { return pos + n <= size; }

  bool i32(int32_t* v) {
    if (!need(4)) return false;
    *v = (int32_t)((uint32_t)p[pos] | ((uint32_t)p[pos + 1] << 8) |
                   ((uint32_t)p[pos + 2] << 16) | ((uint32_t)p[pos + 3] << 24));
    pos += 4;
    return true;
  }

  bool bytes(std::vector<uint8_t>* out, uint32_t n, uint32_t cap) {
    if (n > cap || !need(n)) return false;
    out->assign(p + pos, p + pos + n);
    pos += n;
    return true;
  }

  bool skip(uint32_t n) {
    if (!need(n)) return false;
    pos += n;
    return true;
  }
};

}  // namespace

bool Payload::load(const wchar_t* path, std::string* err) {
  std::vector<uint8_t> raw;
  if (!read_file(path, &raw, err)) return false;

  if (raw.size() < 8 || memcmp(raw.data(), "TBZ2", 4) != 0) {
    *err = "补丁数据格式不正确（缺少 TBZ2 标记）";
    return false;
  }

  Reader r{raw.data(), raw.size(), 4};
  int32_t n = 0;
  if (!r.i32(&n) || n < 0 || n > 200000) {
    *err = "补丁数据头损坏";
    return false;
  }

  patches.clear();
  patches.reserve((size_t)n);
  for (int32_t i = 0; i < n; i++) {
    Patch pt;
    int32_t off = 0, oldLen = 0, newLen = 0;
    if (!r.i32(&off) || !r.i32(&oldLen) || oldLen < 0 ||
        !r.bytes(&pt.oldBytes, (uint32_t)oldLen, kMaxStringBytes) ||
        !r.i32(&newLen) || newLen < 0 ||
        !r.bytes(&pt.newBytes, (uint32_t)newLen, kMaxStringBytes)) {
      *err = "补丁条目损坏";
      return false;
    }
    pt.offset = (uint32_t)off;
    patches.push_back(std::move(pt));
  }

  int32_t textLen = 0;
  if (!r.i32(&textLen) || textLen < 0 ||
      !r.bytes(&text, (uint32_t)textLen, 32u * 1024 * 1024)) {
    *err = "译文数据损坏";
    return false;
  }

  int32_t verLen = 0;
  if (!r.i32(&verLen) || verLen < 0 || verLen > 256) {
    *err = "版本字段损坏";
    return false;
  }
  if (!r.need((size_t)verLen)) {
    *err = "版本字段损坏";
    return false;
  }
  version.assign((const char*)r.p + r.pos, (size_t)verLen);
  r.pos += (size_t)verLen;

  int32_t exeSizeValue = 0;
  if (!r.i32(&exeSizeValue) || exeSizeValue <= 0) {
    *err = "exe 大小字段损坏";
    return false;
  }
  exeSize = (uint32_t)exeSizeValue;
  int32_t shaLen = 0;
  if (!r.i32(&shaLen) || shaLen != 32 || !r.need(32)) {
    *err = "exe 校验字段损坏";
    return false;
  }
  memcpy(exeSha, r.p + r.pos, 32);
  r.pos += 32;

  if (!r.i32(&shaLen) || shaLen != 32 || !r.need(32)) {
    *err = "译文校验字段损坏";
    return false;
  }
  memcpy(textSha, r.p + r.pos, 32);
  r.pos += 32;

  int32_t m = 0;
  if (!r.i32(&m) || m < 0 || m > 200000) {
    *err = "长度常量表损坏";
    return false;
  }
  edits.clear();
  edits.reserve((size_t)m);
  for (int32_t i = 0; i < m; i++) {
    LenEdit e;
    int32_t off = 0;
    if (!r.i32(&off) || !r.i32(&e.oldValue) || !r.i32(&e.newValue)) {
      *err = "长度常量条目损坏";
      return false;
    }
    e.offset = (uint32_t)off;
    edits.push_back(e);
  }

  return true;
}
