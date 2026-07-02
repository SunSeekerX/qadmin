// 极简 ZIP 写入器（STORE 存储法，无压缩）+ CRC32。无第三方 zip 依赖，自包含。
// 仅支持顺序追加文件条目 + finalize 出 central directory，足够 batchGenCode 下载用。
// 产物为标准 PKZIP，可被任意解压工具打开。
#ifndef QADMIN_ZIP_WRITER_H
#define QADMIN_ZIP_WRITER_H

#include <stddef.h>

typedef struct zip_writer zip_writer_t;

// 新建写入器（内部动态缓冲）。失败返回 NULL
zip_writer_t *zip_writer_new(void);

// 追加一个文件条目：name 为 zip 内相对路径，data/len 为内容
void zip_writer_add(zip_writer_t *zw, const char *name, const char *data, size_t len);

// 收尾，写 central directory。返回内部缓冲指针，out_len 写回总长度。
// 缓冲随 zip_writer_free 释放，调用方需在 free 前用完（通常 copy 进 MHD 响应）
const unsigned char *zip_writer_finalize(zip_writer_t *zw, size_t *out_len);

void zip_writer_free(zip_writer_t *zw);

#endif
