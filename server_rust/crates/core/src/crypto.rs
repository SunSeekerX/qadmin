use aes_gcm::aead::Aead;
use aes_gcm::{Aes256Gcm, KeyInit, Nonce};
use base64::Engine;
use base64::engine::general_purpose::STANDARD as BASE64;
use rand::Rng;
use sha2::{Digest, Sha256};

pub fn hash_bcrypt(password: &str) -> Result<String, String> {
  bcrypt::hash(password, bcrypt::DEFAULT_COST).map_err(|e| e.to_string())
}

pub fn check_bcrypt(password: &str, hashed: &str) -> bool {
  bcrypt::verify(password, hashed).unwrap_or(false)
}

// 字段级 AES-256-GCM 加密，与 NestJS crypto.ts 完全一致（跨后端密文互通）
// 密钥 = SHA256(FIELD_ENCRYPT_KEY)；密文格式 = base64(iv[12] + authTag[16] + ciphertext)
// 局限：随机 IV，同一明文每次密文不同，加密列不可按值 WHERE 查询

// 由 FIELD_ENCRYPT_KEY 派生 32 字节密钥
fn field_key() -> Result<[u8; 32], String> {
  let secret = std::env::var("FIELD_ENCRYPT_KEY")
    .map_err(|_| "未配置 FIELD_ENCRYPT_KEY，无法使用字段加密".to_string())?;
  if secret.is_empty() {
    return Err("未配置 FIELD_ENCRYPT_KEY，无法使用字段加密".to_string());
  }
  let digest = Sha256::digest(secret.as_bytes());
  Ok(digest.into())
}

// 加密：返回 base64(iv[12] + authTag[16] + 密文)
pub fn encrypt_field(plain: &str) -> Result<String, String> {
  if plain.is_empty() {
    return Ok(plain.to_string());
  }
  let key = field_key()?;
  let cipher = Aes256Gcm::new_from_slice(&key).map_err(|e| e.to_string())?;
  let mut iv = [0u8; 12];
  rand::rng().fill_bytes(&mut iv);
  let nonce = Nonce::from(iv);
  // aes-gcm 返回 ciphertext || tag(16)，需重排为 NestJS 的 iv + tag + ct
  let ct_and_tag = cipher
    .encrypt(&nonce, plain.as_bytes())
    .map_err(|e| e.to_string())?;
  let tag_start = ct_and_tag.len().saturating_sub(16);
  let (ct, tag) = ct_and_tag.split_at(tag_start);
  let mut out = Vec::with_capacity(12 + 16 + ct.len());
  out.extend_from_slice(&iv);
  out.extend_from_slice(tag);
  out.extend_from_slice(ct);
  Ok(BASE64.encode(out))
}

// 解密：解析失败（历史明文/密钥变更）原样返回
pub fn decrypt_field(stored: &str) -> String {
  if stored.is_empty() {
    return stored.to_string();
  }
  match decrypt_field_inner(stored) {
    Ok(plain) => plain,
    Err(e) => {
      tracing::warn!("字段解密失败，原样返回: {e}");
      stored.to_string()
    }
  }
}

fn decrypt_field_inner(stored: &str) -> Result<String, String> {
  let raw = BASE64.decode(stored).map_err(|e| e.to_string())?;
  if raw.len() < 28 {
    return Err("密文长度不足".into());
  }
  let iv = &raw[0..12];
  let tag = &raw[12..28];
  let ct = &raw[28..];
  let key = field_key()?;
  let cipher = Aes256Gcm::new_from_slice(&key).map_err(|e| e.to_string())?;
  let nonce: &Nonce<_> = iv.try_into().map_err(|_| "无效的 IV 长度")?;
  // 重排回 aes-gcm 期望的 ciphertext || tag
  let mut ct_and_tag = Vec::with_capacity(ct.len() + 16);
  ct_and_tag.extend_from_slice(ct);
  ct_and_tag.extend_from_slice(tag);
  let plain = cipher
    .decrypt(nonce, ct_and_tag.as_slice())
    .map_err(|e| e.to_string())?;
  String::from_utf8(plain).map_err(|e| e.to_string())
}
