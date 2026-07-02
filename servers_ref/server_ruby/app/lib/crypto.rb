require 'openssl'
require 'base64'

# 字段级 AES-256-GCM 加密，逐字对齐 NestJS server/src/common/crypto.ts、PHP app/common/Crypto.php
# 存储格式：base64(iv[12] + authTag[16] + 密文)
# 密钥：SHA256(FIELD_ENCRYPT_KEY) 取 32 字节
# 局限：随机 IV 语义安全，同一明文每次密文不同，加密列不可按值 WHERE 查询
#
# 注意：本项目 mail/sms/social 等敏感列与 NestJS 一致「明文落库 + 出参打码」，并未启用本加密
#       （三套后端共库读写，加密会让 NestJS/Go/Rust 把密文当 secret 发给 SMTP/OAuth）。
#       本模块仅为契约对齐与未来需要密文落库的字段预留，落库逻辑见 Sensitive.mask_or_keep。
module Crypto
  module_function

  ALGORITHM = 'aes-256-gcm'.freeze

  # 由 FIELD_ENCRYPT_KEY 派生 32 字节密钥
  def key
    secret = Env.field_encrypt_key
    raise '未配置 FIELD_ENCRYPT_KEY，无法使用字段加密' if secret.empty?

    OpenSSL::Digest::SHA256.digest(secret)
  end

  # 加密：返回 base64(iv[12] + authTag[16] + 密文)。空串/nil 原样返回
  def field_encrypt(plain)
    return plain if plain.nil? || plain == ''

    cipher = OpenSSL::Cipher.new(ALGORITHM)
    cipher.encrypt
    cipher.key = key
    iv = cipher.random_iv # 12 字节（GCM 默认 IV 长度）
    encrypted = cipher.update(plain.to_s) + cipher.final
    Base64.strict_encode64(iv + cipher.auth_tag + encrypted)
  end

  # 解密：失败（历史明文/密钥变更）原样返回并打印堆栈
  def field_decrypt(stored)
    return stored if stored.nil? || stored == ''

    raw = Base64.strict_decode64(stored)
    iv = raw[0, 12]
    auth_tag = raw[12, 16]
    encrypted = raw[28..] || ''
    decipher = OpenSSL::Cipher.new(ALGORITHM)
    decipher.decrypt
    decipher.key = key
    decipher.iv = iv
    decipher.auth_tag = auth_tag
    decipher.update(encrypted) + decipher.final
  rescue StandardError => e
    warn e.full_message
    stored
  end
end
