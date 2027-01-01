// 字段级 AES-256-GCM 加密声明（crypto.c 落地）。对齐 NestJS server/src/common/crypto.ts
// 加密：返回 base64(iv[12]+authTag[16]+密文)；解密失败原样返回。空串/NULL 原样返回
// 返回值均为 malloc 串（NULL 输入返回 NULL），调用方 free
// 共用模块：mail/sms(api_key/api_secret/password) + social(client_secret)
#ifndef QADMIN_CRYPTO_H
#define QADMIN_CRYPTO_H

#include <stdbool.h>

// 加密明文 → base64 密文。空串原样返回（strdup）；无密钥/失败原样返回明文
char *crypto_encrypt_field(const char *plain);

// 解密 base64 密文 → 明文。空串原样返回；解析/校验失败原样返回（历史明文兼容）
char *crypto_decrypt_field(const char *stored);

// 生成 32 位十六进制随机 UUID（优先读取 /dev/urandom）
void crypto_gen_uuid(char *out, int size);

#endif
