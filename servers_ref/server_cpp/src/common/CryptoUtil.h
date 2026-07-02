// 字段级 AES-256-GCM 加密 — 逐字对齐跨后端契约 server/src/common/crypto.ts
// 算法 aes-256-gcm；密钥 = SHA256(FIELD_ENCRYPT_KEY) 取 32 字节
// 存储格式 base64( iv[12] + authTag[16] + 密文 )；空串/空原样返回；解密失败原样返回并打印堆栈
//
// 现状对齐：NestJS/C# 真值源均未对任何列实际启用列加密（init.sql 种子为明文，
// 共享同一 MySQL 时若一端写密文其它端无法解密）。本工具按契约提供，敏感列当前
// 走「明文落库 + 出参打码」（见 SensitiveUtil），与 NestJS @Sensitive 行为一致。

#pragma once

#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "common/Env.h"

namespace CryptoUtil {

// base64 编解码（OpenSSL EVP_EncodeBlock/DecodeBlock，无换行）
inline std::string base64Encode(const unsigned char* data, size_t len) {
  if (len == 0) return "";
  std::string out;
  out.resize(4 * ((len + 2) / 3));
  int n = EVP_EncodeBlock(reinterpret_cast<unsigned char*>(out.data()), data, static_cast<int>(len));
  out.resize(n);
  return out;
}

inline std::vector<unsigned char> base64Decode(const std::string& in) {
  if (in.empty()) return {};
  std::vector<unsigned char> out(3 * (in.size() / 4) + 3);
  int n = EVP_DecodeBlock(out.data(), reinterpret_cast<const unsigned char*>(in.data()), static_cast<int>(in.size()));
  if (n < 0) return {};
  // EVP_DecodeBlock 按 4 字节组解码，尾部 '=' 计入；按 padding 修正真实长度
  size_t pad = 0;
  if (in.size() >= 1 && in[in.size() - 1] == '=') pad++;
  if (in.size() >= 2 && in[in.size() - 2] == '=') pad++;
  out.resize(static_cast<size_t>(n) - pad);
  return out;
}

// 由 FIELD_ENCRYPT_KEY 派生 32 字节密钥（SHA256）
inline std::vector<unsigned char> deriveKey() {
  const std::string& secret = Env::get().fieldEncryptKey;
  if (secret.empty()) throw std::runtime_error("未配置 FIELD_ENCRYPT_KEY，无法使用字段加密");
  std::vector<unsigned char> key(SHA256_DIGEST_LENGTH);
  SHA256(reinterpret_cast<const unsigned char*>(secret.data()), secret.size(), key.data());
  return key;
}

// 加密：返回 base64(iv[12] + authTag[16] + 密文)；空串/空原样返回
inline std::string encryptField(const std::string& plain) {
  if (plain.empty()) return plain;
  auto key = deriveKey();
  unsigned char iv[12];
  if (RAND_bytes(iv, sizeof(iv)) != 1) throw std::runtime_error("生成 IV 失败");

  EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
  if (!ctx) throw std::runtime_error("EVP_CIPHER_CTX_new 失败");
  std::vector<unsigned char> cipher(plain.size());
  unsigned char tag[16];
  int len = 0, cipherLen = 0;
  try {
    if (EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1) throw std::runtime_error("EncryptInit 失败");
    if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 12, nullptr) != 1) throw std::runtime_error("SET_IVLEN 失败");
    if (EVP_EncryptInit_ex(ctx, nullptr, nullptr, key.data(), iv) != 1) throw std::runtime_error("EncryptInit key/iv 失败");
    if (EVP_EncryptUpdate(ctx, cipher.data(), &len, reinterpret_cast<const unsigned char*>(plain.data()),
                          static_cast<int>(plain.size())) != 1)
      throw std::runtime_error("EncryptUpdate 失败");
    cipherLen = len;
    if (EVP_EncryptFinal_ex(ctx, cipher.data() + len, &len) != 1) throw std::runtime_error("EncryptFinal 失败");
    cipherLen += len;
    if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, 16, tag) != 1) throw std::runtime_error("GET_TAG 失败");
  } catch (...) {
    EVP_CIPHER_CTX_free(ctx);
    throw;
  }
  EVP_CIPHER_CTX_free(ctx);

  // 拼 iv(12) + tag(16) + 密文
  std::vector<unsigned char> packed;
  packed.reserve(12 + 16 + cipherLen);
  packed.insert(packed.end(), iv, iv + 12);
  packed.insert(packed.end(), tag, tag + 16);
  packed.insert(packed.end(), cipher.begin(), cipher.begin() + cipherLen);
  return base64Encode(packed.data(), packed.size());
}

// 解密：base64 解码 → 切 iv[0:12]+tag[12:28]+密文[28:]；失败（历史明文/换密钥）原样返回并打印堆栈
inline std::string decryptField(const std::string& stored) {
  if (stored.empty()) return stored;
  try {
    auto raw = base64Decode(stored);
    if (raw.size() < 28) return stored;  // 不足 iv+tag，按历史明文处理
    auto key = deriveKey();
    const unsigned char* iv = raw.data();
    unsigned char tag[16];
    std::memcpy(tag, raw.data() + 12, 16);
    const unsigned char* cipher = raw.data() + 28;
    int cipherLen = static_cast<int>(raw.size() - 28);

    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) throw std::runtime_error("EVP_CIPHER_CTX_new 失败");
    std::vector<unsigned char> plain(cipherLen > 0 ? cipherLen : 1);
    int len = 0, plainLen = 0, ret = 0;
    if (EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) == 1 &&
        EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, 12, nullptr) == 1 &&
        EVP_DecryptInit_ex(ctx, nullptr, nullptr, key.data(), iv) == 1 &&
        EVP_DecryptUpdate(ctx, plain.data(), &len, cipher, cipherLen) == 1) {
      plainLen = len;
      EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, 16, tag);
      ret = EVP_DecryptFinal_ex(ctx, plain.data() + len, &len);
      if (ret == 1) plainLen += len;
    }
    EVP_CIPHER_CTX_free(ctx);
    if (ret != 1) return stored;  // 校验失败：按历史明文原样返回
    return std::string(reinterpret_cast<char*>(plain.data()), plainLen);
  } catch (const std::exception& e) {
    std::cerr << "[crypto.decrypt] " << e.what() << '\n';
    return stored;
  }
}

}  // namespace CryptoUtil
