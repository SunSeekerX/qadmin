// 字段级 AES-256-GCM 加密（对齐 NestJS server/src/common/crypto.ts，跨后端逐字一致）
// 算法 aes-256-gcm；密钥 = SHA256(FIELD_ENCRYPT_KEY) 取 32 字节
// 存储格式 base64(iv[12] + authTag[16] + 密文)；空串/NULL 原样返回
// 解密失败（历史明文 / 换密钥）原样返回并打印堆栈
// 随机 IV 保证语义安全，故加密列不可按值 WHERE 查询
//
// 注：本文件与 mail/sms 模块共用，多任务并行可能重复创建（主控去重，见 openDecisions）
#include "common/crypto.h"
#include "common/env.h"
#include "common/log.h"

#include <openssl/evp.h>
#include <openssl/sha.h>
#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// 标准 base64 字母表（与 Node Buffer.toString('base64') 对齐，带 '=' 补位）
static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

// base64 编码：返回 malloc 串，调用方 free
static char *b64_encode(const unsigned char *in, size_t len) {
  size_t olen = 4 * ((len + 2) / 3);
  char *out = malloc(olen + 1);
  if (!out) return NULL;
  size_t i = 0, o = 0;
  while (i < len) {
    unsigned int a = i < len ? in[i++] : 0;
    unsigned int b = i < len ? in[i++] : 0;
    unsigned int c = i < len ? in[i++] : 0;
    unsigned int triple = (a << 16) | (b << 8) | c;
    out[o++] = B64[(triple >> 18) & 0x3F];
    out[o++] = B64[(triple >> 12) & 0x3F];
    out[o++] = B64[(triple >> 6) & 0x3F];
    out[o++] = B64[triple & 0x3F];
  }
  // 补位
  size_t mod = len % 3;
  if (mod == 1) { out[olen - 1] = '='; out[olen - 2] = '='; }
  else if (mod == 2) { out[olen - 1] = '='; }
  out[olen] = '\0';
  return out;
}

// base64 反查表
static int b64_val(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

// base64 解码：写入 out（容量 out_cap），返回字节数；非法返回 -1
static int b64_decode(const char *in, unsigned char *out, int out_cap) {
  int olen = 0;
  unsigned int buf = 0;
  int bits = 0;
  for (const char *p = in; *p; p++) {
    if (*p == '=' || *p == '\n' || *p == '\r') continue;
    int v = b64_val(*p);
    if (v < 0) return -1;
    buf = (buf << 6) | (unsigned int)v;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      if (olen >= out_cap) return -1;
      out[olen++] = (unsigned char)((buf >> bits) & 0xFF);
    }
  }
  return olen;
}

// 由 FIELD_ENCRYPT_KEY 派生 32 字节密钥（SHA256）。无密钥返回 false
static bool derive_key(unsigned char key[32]) {
  const char *secret = g_env.field_encrypt_key;
  if (!secret || secret[0] == '\0') {
    log_warn("crypto", "未配置 FIELD_ENCRYPT_KEY，无法使用字段加密");
    return false;
  }
  SHA256((const unsigned char *)secret, strlen(secret), key);
  return true;
}

char *crypto_encrypt_field(const char *plain) {
  if (plain == NULL || plain[0] == '\0') return plain ? strdup(plain) : NULL;

  unsigned char key[32];
  if (!derive_key(key)) return strdup(plain);

  unsigned char iv[12];
  if (RAND_bytes(iv, 12) != 1) return strdup(plain);

  size_t plen = strlen(plain);
  unsigned char *ct = malloc(plen + 16);  // 密文 + tag 余量
  if (!ct) return strdup(plain);

  EVP_CIPHER_CTX *cx = EVP_CIPHER_CTX_new();
  if (!cx) { free(ct); return strdup(plain); }

  int ok = 0, outl = 0, ctlen = 0;
  unsigned char tag[16];
  do {
    if (EVP_EncryptInit_ex(cx, EVP_aes_256_gcm(), NULL, NULL, NULL) != 1) break;
    if (EVP_CIPHER_CTX_ctrl(cx, EVP_CTRL_GCM_SET_IVLEN, 12, NULL) != 1) break;
    if (EVP_EncryptInit_ex(cx, NULL, NULL, key, iv) != 1) break;
    if (EVP_EncryptUpdate(cx, ct, &outl, (const unsigned char *)plain, (int)plen) != 1) break;
    ctlen = outl;
    if (EVP_EncryptFinal_ex(cx, ct + ctlen, &outl) != 1) break;
    ctlen += outl;
    if (EVP_CIPHER_CTX_ctrl(cx, EVP_CTRL_GCM_GET_TAG, 16, tag) != 1) break;
    ok = 1;
  } while (0);
  EVP_CIPHER_CTX_free(cx);
  if (!ok) { free(ct); return strdup(plain); }

  // 拼 iv[12] + tag[16] + 密文 → base64
  int raw_len = 12 + 16 + ctlen;
  unsigned char *raw = malloc(raw_len);
  if (!raw) { free(ct); return strdup(plain); }
  memcpy(raw, iv, 12);
  memcpy(raw + 12, tag, 16);
  memcpy(raw + 28, ct, ctlen);
  free(ct);

  char *b64 = b64_encode(raw, raw_len);
  free(raw);
  return b64 ? b64 : strdup(plain);
}

char *crypto_decrypt_field(const char *stored) {
  if (stored == NULL || stored[0] == '\0') return stored ? strdup(stored) : NULL;

  unsigned char key[32];
  if (!derive_key(key)) return strdup(stored);

  size_t slen = strlen(stored);
  unsigned char *raw = malloc(slen);  // 解码后必 <= 输入长度
  if (!raw) return strdup(stored);
  int raw_len = b64_decode(stored, raw, (int)slen);
  if (raw_len < 28) {  // 至少 iv12 + tag16
    free(raw);
    return strdup(stored);
  }

  unsigned char *iv = raw;
  unsigned char *tag = raw + 12;
  unsigned char *ct = raw + 28;
  int ctlen = raw_len - 28;

  unsigned char *pt = malloc(ctlen + 1);
  if (!pt) { free(raw); return strdup(stored); }

  EVP_CIPHER_CTX *cx = EVP_CIPHER_CTX_new();
  if (!cx) { free(pt); free(raw); return strdup(stored); }

  int ok = 0, outl = 0, ptlen = 0;
  do {
    if (EVP_DecryptInit_ex(cx, EVP_aes_256_gcm(), NULL, NULL, NULL) != 1) break;
    if (EVP_CIPHER_CTX_ctrl(cx, EVP_CTRL_GCM_SET_IVLEN, 12, NULL) != 1) break;
    if (EVP_DecryptInit_ex(cx, NULL, NULL, key, iv) != 1) break;
    if (EVP_DecryptUpdate(cx, pt, &outl, ct, ctlen) != 1) break;
    ptlen = outl;
    if (EVP_CIPHER_CTX_ctrl(cx, EVP_CTRL_GCM_SET_TAG, 16, tag) != 1) break;
    if (EVP_DecryptFinal_ex(cx, pt + ptlen, &outl) != 1) break;  // tag 校验失败在此
    ptlen += outl;
    ok = 1;
  } while (0);
  EVP_CIPHER_CTX_free(cx);
  free(raw);

  if (!ok) {
    free(pt);
    log_warn("crypto", "字段解密失败（历史明文或密钥变更），原样返回");
    return strdup(stored);
  }
  pt[ptlen] = '\0';
  return (char *)pt;
}

void crypto_gen_uuid(char *out, int size) {
  static const char *hex = "0123456789abcdef";
  int n = size - 1 < 32 ? size - 1 : 32;
  FILE *f = fopen("/dev/urandom", "rb");
  if (f) {
    for (int i = 0; i < n; i++) { int c = fgetc(f); out[i] = hex[(c < 0 ? 0 : c) & 0xF]; }
    fclose(f);
  } else {
    static int seeded = 0;
    if (!seeded) { srand((unsigned)(time(NULL) ^ (long)(size_t)&seeded)); seeded = 1; }
    for (int i = 0; i < n; i++) out[i] = hex[rand() & 0xF];
  }
  out[n] = '\0';
}
