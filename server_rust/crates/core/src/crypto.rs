use aes_gcm::aead::Aead;
use aes_gcm::{Aes256Gcm, KeyInit, Nonce};
use base64::Engine;
use base64::engine::general_purpose::STANDARD as BASE64;
use rand::Rng;
use sha2::{Digest, Sha256};

// 掩码占位或空（编辑配置时不覆盖真实密钥）
pub fn is_masked_or_empty(s: &str) -> bool {
  s.is_empty() || s.chars().all(|c| c == '*')
}

// 与 Go (bcrypt.DefaultCost=10) / NestJS (bcrypt.hash(..., 10)) 全栈对齐，避免 cost=12 造成 4x 跨端算力放大
pub const BCRYPT_COST: u32 = 10;

pub fn hash_bcrypt(password: &str) -> Result<String, String> {
  bcrypt::hash(password, BCRYPT_COST).map_err(|e| e.to_string())
}

pub fn check_bcrypt(password: &str, hashed: &str) -> bool {
  bcrypt::verify(password, hashed).unwrap_or(false)
}

// 将 CPU 密集型 bcrypt 卸载到 Tokio blocking 线程池，避免并发登录卡死异步工作线程
pub async fn hash_bcrypt_async(password: String) -> Result<String, String> {
  tokio::task::spawn_blocking(move || hash_bcrypt(&password))
    .await
    .map_err(|e| format!("bcrypt task join error: {e}"))?
}

pub async fn check_bcrypt_async(password: String, hashed: String) -> bool {
  tokio::task::spawn_blocking(move || check_bcrypt(&password, &hashed))
    .await
    .unwrap_or(false)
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

#[cfg(test)]
mod tests {
  use super::*;
  use std::time::{Duration, Instant};

  #[tokio::test]
  async fn bcrypt_async_uses_cost_10_and_verifies_legacy_cost_12() {
    let h10 = hash_bcrypt_async("Secret@123".to_string())
      .await
      .expect("hash cost 10");
    assert!(
      h10.starts_with("$2b$10$") || h10.starts_with("$2a$10$") || h10.starts_with("$2y$10$"),
      "expected cost 10 hash, got {h10}"
    );
    assert!(check_bcrypt_async("Secret@123".to_string(), h10.clone()).await);
    assert!(!check_bcrypt_async("wrong".to_string(), h10).await);

    // 存量 cost=12 哈希仍必须兼容校验
    let h12 = tokio::task::spawn_blocking(|| bcrypt::hash("Legacy@123", 12).unwrap())
      .await
      .unwrap();
    assert!(check_bcrypt_async("Legacy@123".to_string(), h12).await);
  }

  #[test]
  fn bench_bcrypt_cost_and_tokio_worker_responsiveness() {
    // 1) 单次 cost=12 vs cost=10 实测耗时对比
    let t12 = Instant::now();
    let h12 = bcrypt::hash("BenchPwd#1", 12).unwrap();
    let cost12_hash_ms = t12.elapsed().as_secs_f64() * 1000.0;

    let t10 = Instant::now();
    let h10 = hash_bcrypt("BenchPwd#1").unwrap();
    let cost10_hash_ms = t10.elapsed().as_secs_f64() * 1000.0;

    // 2) 2-worker Tokio 运行时上模拟 4 路并发登录时，无关异步健康检查任务的尾延迟对比
    let rt = tokio::runtime::Builder::new_multi_thread()
      .worker_threads(2)
      .enable_all()
      .build()
      .unwrap();

    // BEFORE: 在 async worker 上同步调用 cost=12 bcrypt
    let before_ping_ms = rt.block_on(async {
      let mut handles = Vec::new();
      for _ in 0..4 {
        let h = h12.clone();
        handles.push(tokio::spawn(async move {
          let _ = check_bcrypt("BenchPwd#1", &h);
        }));
      }
      // 让登录任务先占满 worker
      tokio::task::yield_now().await;
      let ping_start = Instant::now();
      tokio::spawn(async {}).await.unwrap();
      let ping_ms = ping_start.elapsed().as_secs_f64() * 1000.0;
      for h in handles {
        h.await.unwrap();
      }
      ping_ms
    });

    // AFTER: spawn_blocking + cost=10
    let after_ping_ms = rt.block_on(async {
      let mut handles = Vec::new();
      for _ in 0..4 {
        let h = h10.clone();
        handles.push(tokio::spawn(async move {
          let _ = check_bcrypt_async("BenchPwd#1".to_string(), h).await;
        }));
      }
      tokio::task::yield_now().await;
      let ping_start = Instant::now();
      tokio::spawn(async {}).await.unwrap();
      let ping_ms = ping_start.elapsed().as_secs_f64() * 1000.0;
      for h in handles {
        h.await.unwrap();
      }
      ping_ms
    });

    eprintln!(
      "[BENCH rust_bcrypt] cost12_hash={cost12_hash_ms:.2}ms cost10_hash={cost10_hash_ms:.2}ms | 2-worker concurrent_login_ping: sync_cost12={before_ping_ms:.2}ms spawn_blocking_cost10={after_ping_ms:.2}ms"
    );
    assert!(
      Duration::from_secs_f64(after_ping_ms / 1000.0) < Duration::from_millis(100),
      "spawn_blocking should keep async worker responsive, got {after_ping_ms:.2}ms"
    );
  }
}
