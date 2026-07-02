// 极简 ZIP 写入器实现（zip_writer.h 落地）：STORE 存储法 + 标准 CRC32
// 结构：[local file header + data]... + [central directory record]... + [end of central directory]
// 仅本进程内拼内存缓冲；多线程下每个请求独立 new/free，无共享状态
#include "common/zip_writer.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// ---- CRC32（标准多项式 0xEDB88320，按需建表）----
static uint32_t crc32_table[256];
static int crc32_ready = 0;

static void crc32_init(void) {
  for (uint32_t i = 0; i < 256; i++) {
    uint32_t c = i;
    for (int k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
    crc32_table[i] = c;
  }
  crc32_ready = 1;
}

static uint32_t crc32_buf(const unsigned char *buf, size_t len) {
  if (!crc32_ready) crc32_init();
  uint32_t c = 0xFFFFFFFFu;
  for (size_t i = 0; i < len; i++) c = crc32_table[(c ^ buf[i]) & 0xFF] ^ (c >> 8);
  return c ^ 0xFFFFFFFFu;
}

// ---- 条目元数据（finalize 时写 central directory 用）----
typedef struct {
  char *name;
  uint32_t crc;
  uint32_t size;       // STORE：压缩前后等长
  uint32_t local_off;  // local header 在缓冲中的偏移
} zip_entry_t;

struct zip_writer {
  unsigned char *buf;
  size_t len;
  size_t cap;
  zip_entry_t *entries;
  int entry_count;
  int entry_cap;
};

static void buf_ensure(zip_writer_t *zw, size_t extra) {
  if (zw->len + extra <= zw->cap) return;
  size_t ncap = zw->cap ? zw->cap * 2 : 8192;
  while (ncap < zw->len + extra) ncap *= 2;
  zw->buf = realloc(zw->buf, ncap);
  zw->cap = ncap;
}

static void buf_put(zip_writer_t *zw, const void *data, size_t len) {
  buf_ensure(zw, len);
  memcpy(zw->buf + zw->len, data, len);
  zw->len += len;
}

static void put_u16(zip_writer_t *zw, uint16_t v) {
  unsigned char b[2] = { (unsigned char)(v & 0xFF), (unsigned char)((v >> 8) & 0xFF) };
  buf_put(zw, b, 2);
}

static void put_u32(zip_writer_t *zw, uint32_t v) {
  unsigned char b[4] = {
    (unsigned char)(v & 0xFF), (unsigned char)((v >> 8) & 0xFF),
    (unsigned char)((v >> 16) & 0xFF), (unsigned char)((v >> 24) & 0xFF),
  };
  buf_put(zw, b, 4);
}

zip_writer_t *zip_writer_new(void) {
  zip_writer_t *zw = calloc(1, sizeof(zip_writer_t));
  return zw;
}

void zip_writer_add(zip_writer_t *zw, const char *name, const char *data, size_t len) {
  if (!zw || !name) return;
  if (zw->entry_count >= zw->entry_cap) {
    zw->entry_cap = zw->entry_cap ? zw->entry_cap * 2 : 16;
    zw->entries = realloc(zw->entries, zw->entry_cap * sizeof(zip_entry_t));
  }
  uint32_t crc = crc32_buf((const unsigned char *)data, len);
  uint16_t nlen = (uint16_t)strlen(name);
  uint32_t local_off = (uint32_t)zw->len;

  // local file header（signature 0x04034b50）
  put_u32(zw, 0x04034b50);
  put_u16(zw, 20);     // version needed
  put_u16(zw, 0);      // flags
  put_u16(zw, 0);      // method=0 STORE
  put_u16(zw, 0);      // mod time
  put_u16(zw, 0);      // mod date
  put_u32(zw, crc);
  put_u32(zw, (uint32_t)len);  // compressed size
  put_u32(zw, (uint32_t)len);  // uncompressed size
  put_u16(zw, nlen);
  put_u16(zw, 0);      // extra len
  buf_put(zw, name, nlen);
  buf_put(zw, data, len);

  zip_entry_t *e = &zw->entries[zw->entry_count++];
  e->name = strdup(name);
  e->crc = crc;
  e->size = (uint32_t)len;
  e->local_off = local_off;
}

const unsigned char *zip_writer_finalize(zip_writer_t *zw, size_t *out_len) {
  uint32_t cd_off = (uint32_t)zw->len;
  // central directory records（signature 0x02014b50）
  for (int i = 0; i < zw->entry_count; i++) {
    zip_entry_t *e = &zw->entries[i];
    uint16_t nlen = (uint16_t)strlen(e->name);
    put_u32(zw, 0x02014b50);
    put_u16(zw, 20);     // version made by
    put_u16(zw, 20);     // version needed
    put_u16(zw, 0);      // flags
    put_u16(zw, 0);      // method STORE
    put_u16(zw, 0);      // mod time
    put_u16(zw, 0);      // mod date
    put_u32(zw, e->crc);
    put_u32(zw, e->size);
    put_u32(zw, e->size);
    put_u16(zw, nlen);
    put_u16(zw, 0);      // extra len
    put_u16(zw, 0);      // comment len
    put_u16(zw, 0);      // disk number start
    put_u16(zw, 0);      // internal attrs
    put_u32(zw, 0);      // external attrs
    put_u32(zw, e->local_off);
    buf_put(zw, e->name, nlen);
  }
  uint32_t cd_size = (uint32_t)zw->len - cd_off;
  // end of central directory（signature 0x06054b50）
  put_u32(zw, 0x06054b50);
  put_u16(zw, 0);                          // disk number
  put_u16(zw, 0);                          // cd start disk
  put_u16(zw, (uint16_t)zw->entry_count);  // entries on this disk
  put_u16(zw, (uint16_t)zw->entry_count);  // total entries
  put_u32(zw, cd_size);
  put_u32(zw, cd_off);
  put_u16(zw, 0);                          // comment len

  if (out_len) *out_len = zw->len;
  return zw->buf;
}

void zip_writer_free(zip_writer_t *zw) {
  if (!zw) return;
  for (int i = 0; i < zw->entry_count; i++) free(zw->entries[i].name);
  free(zw->entries);
  free(zw->buf);
  free(zw);
}
