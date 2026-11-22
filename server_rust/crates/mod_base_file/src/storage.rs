// 文件存储抽象，对齐 NestJS file_storage。
// local：本地磁盘（tokio fs）；s3/ftp/sftp：通过 opendal 统一访问（AWS/MinIO/OSS/COS、FTP、SFTP）。
use std::path::PathBuf;

use opendal::Operator;
use serde_json::Value;

use qadmin_core::error::{AppError, AppResult};

#[derive(Clone)]
pub struct StorageConfig {
  pub base_path: String,
  pub domain: String,
  pub endpoint: String,
  pub region: String,
  pub bucket: String,
  pub access_key: String,
  pub secret_key: String,
  pub host: String,
  pub port: u16,
  pub username: String,
  pub password: String,
  // 仅 ftp：放开默认拦截的 separate transfer host（PASV 数据连接落不同主机/IP），缺省 false 跟随安全默认
  pub allow_separate_transfer_host: bool,
}

impl StorageConfig {
  pub fn from_json(v: &Value) -> Self {
    let s = |k: &str| v.get(k).and_then(|x| x.as_str()).unwrap_or("").to_string();
    let port = v
      .get("port")
      .and_then(|x| x.as_u64().or_else(|| x.as_str().and_then(|s| s.parse().ok())))
      .unwrap_or(0) as u16;
    Self {
      base_path: s("basePath"),
      domain: s("domain"),
      endpoint: s("endpoint"),
      region: s("region"),
      bucket: s("bucket"),
      access_key: s("accessKey"),
      secret_key: s("secretKey"),
      host: s("host"),
      port,
      username: s("username"),
      password: s("password"),
      allow_separate_transfer_host: v.get("allowSeparateTransferHost").and_then(|x| x.as_bool()).unwrap_or(false),
    }
  }
}

fn build_url(domain: &str, storage_path: &str) -> String {
  format!("{}/{}", domain.trim_end_matches('/'), storage_path)
}

// 拼远程根目录（ftp/sftp 用 basePath 作为 opendal root）
fn root_or_default(base_path: &str) -> String {
  if base_path.is_empty() { "/".to_string() } else { base_path.to_string() }
}

// 构造 opendal Operator（仅 s3 用；ftp 走 suppaftp、sftp 走 russh 单独实现）
fn build_operator(storage: &str, cfg: &StorageConfig) -> AppResult<Operator> {
  let op = match storage {
    "s3" => {
      let mut b = opendal::services::S3::default()
        .bucket(&cfg.bucket)
        .access_key_id(&cfg.access_key)
        .secret_access_key(&cfg.secret_key);
      if !cfg.endpoint.is_empty() {
        b = b.endpoint(&cfg.endpoint);
      }
      if !cfg.region.is_empty() {
        b = b.region(&cfg.region);
      } else {
        b = b.region("us-east-1");
      }
      Operator::new(b).map_err(opendal_err)?.finish()
    }
    other => return Err(AppError::BadRequest(format!("未知存储类型[{other}]"))),
  };
  Ok(op)
}

fn opendal_err(e: opendal::Error) -> AppError {
  AppError::Internal(format!("存储操作失败: {e}"))
}

// s3 的对象 key 不含前导斜杠；ftp/sftp 已用 root 作 basePath，传相对 path
fn object_key(storage: &str, cfg: &StorageConfig, storage_path: &str) -> String {
  if storage == "s3" && !cfg.base_path.is_empty() {
    format!("{}/{}", cfg.base_path.trim_matches('/'), storage_path.trim_start_matches('/'))
  } else {
    storage_path.trim_start_matches('/').to_string()
  }
}

pub async fn upload(storage: &str, config: &Value, storage_path: &str, content: &[u8]) -> AppResult<String> {
  let cfg = StorageConfig::from_json(config);
  match storage {
    "local" | "" => {
      let full = PathBuf::from(&cfg.base_path).join(storage_path);
      if let Some(dir) = full.parent() {
        tokio::fs::create_dir_all(dir).await.map_err(|e| AppError::Internal(format!("创建目录失败: {e}")))?;
      }
      tokio::fs::write(&full, content).await.map_err(|e| AppError::Internal(format!("写入文件失败: {e}")))?;
      Ok(build_url(&cfg.domain, storage_path).replace('\\', "/"))
    }
    "s3" => {
      let op = build_operator(storage, &cfg)?;
      op.write(&object_key(storage, &cfg, storage_path), content.to_vec()).await.map_err(opendal_err)?;
      // s3 无 domain 时回退 endpoint/bucket
      if cfg.domain.is_empty() {
        let base = format!("{}/{}", cfg.endpoint.trim_end_matches('/'), cfg.bucket);
        Ok(format!("{}/{}", base.trim_end_matches('/'), storage_path))
      } else {
        Ok(build_url(&cfg.domain, storage_path))
      }
    }
    "ftp" => {
      ftp::upload(&cfg, storage_path, content).await?;
      Ok(build_url(&cfg.domain, storage_path))
    }
    "sftp" => {
      sftp::upload(&cfg, storage_path, content).await?;
      Ok(build_url(&cfg.domain, storage_path))
    }
    other => Err(AppError::BadRequest(format!("未知存储类型[{other}]"))),
  }
}

pub async fn delete(storage: &str, config: &Value, storage_path: &str) -> AppResult<()> {
  let cfg = StorageConfig::from_json(config);
  match storage {
    "local" | "" => {
      let full = PathBuf::from(&cfg.base_path).join(storage_path);
      if let Err(e) = tokio::fs::remove_file(&full).await {
        if e.kind() != std::io::ErrorKind::NotFound {
          tracing::error!("删除文件失败: {e}");
        }
      }
      Ok(())
    }
    "s3" => {
      let op = build_operator(storage, &cfg)?;
      op.delete(&object_key(storage, &cfg, storage_path)).await.map_err(opendal_err)?;
      Ok(())
    }
    "ftp" => ftp::delete(&cfg, storage_path).await,
    "sftp" => sftp::delete(&cfg, storage_path).await,
    _ => Ok(()),
  }
}

pub async fn get_content(storage: &str, config: &Value, storage_path: &str) -> AppResult<Vec<u8>> {
  let cfg = StorageConfig::from_json(config);
  match storage {
    "local" | "" => {
      let full = PathBuf::from(&cfg.base_path).join(storage_path);
      tokio::fs::read(&full).await.map_err(|e| AppError::Internal(format!("读取文件失败: {e}")))
    }
    "s3" => {
      let op = build_operator(storage, &cfg)?;
      let buf = op.read(&object_key(storage, &cfg, storage_path)).await.map_err(opendal_err)?;
      Ok(buf.to_vec())
    }
    "ftp" => ftp::get_content(&cfg, storage_path).await,
    "sftp" => sftp::get_content(&cfg, storage_path).await,
    other => Err(AppError::BadRequest(format!("未知存储类型[{other}]"))),
  }
}

// ========== FTP（suppaftp，支持 allow_separate_transfer_host 安全开关）==========
mod ftp {
  use std::io::Cursor;

  use suppaftp::FtpStream;

  use qadmin_core::error::{AppError, AppResult};

  use super::{root_or_default, StorageConfig};

  // 同步 suppaftp 在阻塞线程内执行；连接 → 登录 → 设置 NAT workaround（对齐 NestJS allowSeparateTransferHost）
  fn with_conn<T, F>(cfg: &StorageConfig, f: F) -> AppResult<T>
  where
    F: FnOnce(&mut FtpStream) -> Result<T, suppaftp::FtpError>,
  {
    let host = cfg.host.clone();
    let port = if cfg.port == 0 { 21 } else { cfg.port };
    let user = cfg.username.clone();
    let pass = cfg.password.clone();
    // set_passive_nat_workaround(true) = 接受 PASV 数据连接落不同主机/IP（等价 basic-ftp allowSeparateTransferHost）
    // 缺省 false 跟随安全默认，防 FTP bounce/SSRF
    let allow_separate = cfg.allow_separate_transfer_host;
    let mut conn = FtpStream::connect((host.as_str(), port)).map_err(ftp_err)?;
    conn.set_passive_nat_workaround(allow_separate);
    conn.login(&user, &pass).map_err(ftp_err)?;
    let r = f(&mut conn).map_err(ftp_err)?;
    let _ = conn.quit();
    Ok(r)
  }

  fn ftp_err(e: suppaftp::FtpError) -> AppError {
    AppError::Internal(format!("FTP 操作失败: {e}"))
  }

  fn remote_path(cfg: &StorageConfig, storage_path: &str) -> String {
    let base = root_or_default(&cfg.base_path);
    let base = base.trim_end_matches('/');
    let rel = storage_path.trim_start_matches('/');
    if base.is_empty() || base == "/" {
      rel.to_string()
    } else {
      format!("{base}/{rel}")
    }
  }

  pub async fn upload(cfg: &StorageConfig, storage_path: &str, content: &[u8]) -> AppResult<()> {
    let cfg = cfg.clone();
    let remote = remote_path(&cfg, storage_path);
    let data = content.to_vec();
    tokio::task::spawn_blocking(move || {
      with_conn(&cfg, |conn| {
        // 逐级创建目录（FTP 无递归 mkdir，忽略已存在错误）
        if let Some(dir) = remote.rsplit_once('/').map(|(d, _)| d) {
          let mut cur = String::new();
          for part in dir.trim_matches('/').split('/') {
            if part.is_empty() {
              continue;
            }
            cur.push('/');
            cur.push_str(part);
            let _ = conn.mkdir(&cur);
          }
        }
        let mut reader = Cursor::new(data);
        conn.put_file(&remote, &mut reader)?;
        Ok(())
      })
    })
    .await
    .map_err(|e| AppError::Internal(format!("FTP 任务失败: {e}")))?
  }

  pub async fn delete(cfg: &StorageConfig, storage_path: &str) -> AppResult<()> {
    let cfg = cfg.clone();
    let remote = remote_path(&cfg, storage_path);
    tokio::task::spawn_blocking(move || {
      with_conn(&cfg, |conn| {
        let _ = conn.rm(&remote);
        Ok(())
      })
    })
    .await
    .map_err(|e| AppError::Internal(format!("FTP 任务失败: {e}")))?
  }

  pub async fn get_content(cfg: &StorageConfig, storage_path: &str) -> AppResult<Vec<u8>> {
    let cfg = cfg.clone();
    let remote = remote_path(&cfg, storage_path);
    tokio::task::spawn_blocking(move || {
      with_conn(&cfg, |conn| {
        let cursor = conn.retr_as_buffer(&remote)?;
        Ok(cursor.into_inner())
      })
    })
    .await
    .map_err(|e| AppError::Internal(format!("FTP 任务失败: {e}")))?
  }


}

// ========== SFTP（russh，跨平台；opendal 的 sftp 服务依赖 openssh 仅 Unix）==========
mod sftp {
  use std::path::Path;
  use std::sync::Arc;

  use russh::client;
  use russh_sftp::client::SftpSession;

  use qadmin_core::error::{AppError, AppResult};

  use super::{root_or_default, StorageConfig};

  struct NoVerify;

  impl client::Handler for NoVerify {
    type Error = russh::Error;
    // 不校验 host key（与 NestJS ssh2-sftp-client 默认一致）
    async fn check_server_key(&mut self, _key: &russh::keys::ssh_key::PublicKey) -> Result<bool, Self::Error> {
      Ok(true)
    }
  }

  async fn connect(cfg: &StorageConfig) -> AppResult<(client::Handle<NoVerify>, SftpSession)> {
    let port = if cfg.port == 0 { 22 } else { cfg.port };
    let config = Arc::new(client::Config::default());
    let mut handle = client::connect(config, (cfg.host.as_str(), port), NoVerify)
      .await
      .map_err(|e| AppError::Internal(format!("SFTP 连接失败: {e}")))?;
    let authed = handle
      .authenticate_password(&cfg.username, &cfg.password)
      .await
      .map_err(|e| AppError::Internal(format!("SFTP 认证失败: {e}")))?;
    if !authed.success() {
      return Err(AppError::BadRequest("SFTP 认证失败：用户名或密码错误".into()));
    }
    let channel = handle.channel_open_session().await.map_err(|e| AppError::Internal(format!("SFTP 开通道失败: {e}")))?;
    channel.request_subsystem(true, "sftp").await.map_err(|e| AppError::Internal(format!("SFTP 子系统失败: {e}")))?;
    let sftp = SftpSession::new(channel.into_stream()).await.map_err(|e| AppError::Internal(format!("SFTP 会话失败: {e}")))?;
    Ok((handle, sftp))
  }

  // 拼接 basePath + storagePath（POSIX）
  fn remote_path(cfg: &StorageConfig, storage_path: &str) -> String {
    let base = root_or_default(&cfg.base_path);
    let base = base.trim_end_matches('/');
    let rel = storage_path.trim_start_matches('/');
    if base.is_empty() || base == "/" {
      format!("/{rel}")
    } else {
      format!("{base}/{rel}")
    }
  }

  pub async fn upload(cfg: &StorageConfig, storage_path: &str, content: &[u8]) -> AppResult<()> {
    let (_handle, sftp) = connect(cfg).await?;
    let remote = remote_path(cfg, storage_path);
    // 递归创建父目录
    if let Some(parent) = Path::new(&remote).parent().and_then(|p| p.to_str()) {
      mkdir_all(&sftp, parent).await;
    }
    let mut file = sftp.create(&remote).await.map_err(|e| AppError::Internal(format!("SFTP 创建文件失败: {e}")))?;
    use tokio::io::AsyncWriteExt;
    file.write_all(content).await.map_err(|e| AppError::Internal(format!("SFTP 写入失败: {e}")))?;
    file.shutdown().await.map_err(|e| AppError::Internal(format!("SFTP 关闭失败: {e}")))?;
    Ok(())
  }

  pub async fn delete(cfg: &StorageConfig, storage_path: &str) -> AppResult<()> {
    let (_handle, sftp) = connect(cfg).await?;
    let remote = remote_path(cfg, storage_path);
    if let Err(e) = sftp.remove_file(&remote).await {
      tracing::error!("SFTP 删除失败: {e}");
    }
    Ok(())
  }

  pub async fn get_content(cfg: &StorageConfig, storage_path: &str) -> AppResult<Vec<u8>> {
    let (_handle, sftp) = connect(cfg).await?;
    let remote = remote_path(cfg, storage_path);
    let mut file = sftp.open(&remote).await.map_err(|e| AppError::Internal(format!("SFTP 打开失败: {e}")))?;
    use tokio::io::AsyncReadExt;
    let mut buf = Vec::new();
    file.read_to_end(&mut buf).await.map_err(|e| AppError::Internal(format!("SFTP 读取失败: {e}")))?;
    Ok(buf)
  }

  // 逐级创建远程目录（忽略已存在错误）
  async fn mkdir_all(sftp: &SftpSession, dir: &str) {
    let mut cur = String::new();
    for part in dir.trim_matches('/').split('/') {
      if part.is_empty() {
        continue;
      }
      cur.push('/');
      cur.push_str(part);
      let _ = sftp.create_dir(&cur).await;
    }
  }
}
