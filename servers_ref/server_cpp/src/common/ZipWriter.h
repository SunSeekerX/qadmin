// 最小 ZIP 写入器（STORE 方法，不压缩）— 用于代码生成批量下载打包
// 纯 C++ 实现 crc32 + 本地文件头 + 中央目录，无外部依赖（archiver 等价物）
// 生成代码体量小，STORE（仅存储）足够；避免引入 zlib/libzip

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ZipWriter {

// crc32（IEEE 802.3 多项式 0xEDB88320），与 zlib crc32 一致
inline uint32_t crc32(const std::string& data) {
  static uint32_t table[256];
  static bool init = false;
  if (!init) {
    for (uint32_t i = 0; i < 256; ++i) {
      uint32_t c = i;
      for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
      table[i] = c;
    }
    init = true;
  }
  uint32_t crc = 0xFFFFFFFFu;
  for (unsigned char byte : data) crc = table[(crc ^ byte) & 0xFFu] ^ (crc >> 8);
  return crc ^ 0xFFFFFFFFu;
}

// 小端写入辅助
inline void put16(std::string& out, uint16_t v) {
  out.push_back(static_cast<char>(v & 0xFF));
  out.push_back(static_cast<char>((v >> 8) & 0xFF));
}
inline void put32(std::string& out, uint32_t v) {
  out.push_back(static_cast<char>(v & 0xFF));
  out.push_back(static_cast<char>((v >> 8) & 0xFF));
  out.push_back(static_cast<char>((v >> 16) & 0xFF));
  out.push_back(static_cast<char>((v >> 24) & 0xFF));
}

struct Entry {
  std::string name;
  std::string content;
};

// 打包多个文件为 ZIP 字节串（STORE 方法）。dos 时间统一填 0（无需真实时间戳）
inline std::string build(const std::vector<Entry>& entries) {
  std::string out;
  struct Central {
    std::string name;
    uint32_t crc;
    uint32_t size;
    uint32_t offset;
  };
  std::vector<Central> centrals;

  for (const auto& e : entries) {
    uint32_t crc = crc32(e.content);
    uint32_t size = static_cast<uint32_t>(e.content.size());
    uint32_t offset = static_cast<uint32_t>(out.size());
    // 本地文件头签名 0x04034b50
    put32(out, 0x04034b50u);
    put16(out, 20);  // version needed
    put16(out, 0);   // flags
    put16(out, 0);   // 压缩方法 0=STORE
    put16(out, 0);   // mod time
    put16(out, 0);   // mod date
    put32(out, crc);
    put32(out, size);  // 压缩后大小 = 原始大小（STORE）
    put32(out, size);  // 原始大小
    put16(out, static_cast<uint16_t>(e.name.size()));
    put16(out, 0);  // extra len
    out += e.name;
    out += e.content;
    centrals.push_back({e.name, crc, size, offset});
  }

  uint32_t centralStart = static_cast<uint32_t>(out.size());
  for (const auto& c : centrals) {
    put32(out, 0x02014b50u);  // 中央目录头签名
    put16(out, 20);           // version made by
    put16(out, 20);           // version needed
    put16(out, 0);            // flags
    put16(out, 0);            // 压缩方法 STORE
    put16(out, 0);            // mod time
    put16(out, 0);            // mod date
    put32(out, c.crc);
    put32(out, c.size);
    put32(out, c.size);
    put16(out, static_cast<uint16_t>(c.name.size()));
    put16(out, 0);  // extra len
    put16(out, 0);  // comment len
    put16(out, 0);  // disk number
    put16(out, 0);  // internal attrs
    put32(out, 0);  // external attrs
    put32(out, c.offset);
    out += c.name;
  }
  uint32_t centralSize = static_cast<uint32_t>(out.size()) - centralStart;

  // 中央目录结束记录 EOCD 0x06054b50
  put32(out, 0x06054b50u);
  put16(out, 0);  // disk number
  put16(out, 0);  // disk with central dir
  put16(out, static_cast<uint16_t>(centrals.size()));
  put16(out, static_cast<uint16_t>(centrals.size()));
  put32(out, centralSize);
  put32(out, centralStart);
  put16(out, 0);  // comment len
  return out;
}

}  // namespace ZipWriter
