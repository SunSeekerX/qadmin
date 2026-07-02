// 请求体内容编码处理（对标 NestJS main.ts:70-120 + common/interceptors.ts ZstdDecompressInterceptor）
//
// express 原生解 identity/gzip/deflate/br；NestJS 额外特殊处理 zstd（压缩 10MB 上限 / 解压 200MB 上限）。
// 此处统一在全局中间件解压 gzip/deflate/zstd 并剥离 Content-Encoding 头，使下游 handler 读到明文 body。
//
// 与 NestJS 的已知差异（动工记录）：
//   1) NestJS 仅对认证后路由解 zstd、纯 @Public 路由 415 拒绝（防 DoS）；此处全局解压，靠 zstd 10MB 压缩上限 + 200MB 解压上限兜底
//   2) br 暂返回 415（Rust 未引入 brotli 请求体解码，AI 客户端几乎不用 br 压缩请求体），待实际需要时再补 brotli crate
//
// body 由全局中间件替换为解压后的字节，下游 proxy_handler/各 handler 的 to_bytes 读到的即明文，对其透明。

use std::io::Read;

use axum::Json;
use axum::body::{Body, to_bytes};
use axum::extract::Request;
use axum::http::{StatusCode, header};
use axum::middleware::Next;
use axum::response::{IntoResponse, Response};
use serde_json::json;

// zstd：压缩 10MB 上限 / 解压 200MB 上限（对标 NestJS ZSTD_COMPRESSED_LIMIT / MAX_DECOMPRESSED_BYTES）
const ZSTD_COMPRESSED_LIMIT: usize = 10 * 1024 * 1024;
const MAX_DECOMPRESSED: usize = 200 * 1024 * 1024;
// gzip/deflate：压缩上限沿用全局 body 限制 50MB
const DEFLATE_COMPRESSED_LIMIT: usize = 50 * 1024 * 1024;

enum DecoderKind {
  Zstd,
  Gzip,
  Deflate,
}

pub async fn content_decode_middleware(req: Request, next: Next) -> Response {
  let encoding = req
    .headers()
    .get(header::CONTENT_ENCODING)
    .and_then(|v| v.to_str().ok())
    .map(|s| s.trim().to_ascii_lowercase())
    .unwrap_or_else(|| "identity".to_string());

  // identity / 空：原样放行，不缓冲 body
  if encoding.is_empty() || encoding == "identity" {
    return next.run(req).await;
  }

  let (compressed_limit, kind) = match encoding.as_str() {
    "zstd" => (ZSTD_COMPRESSED_LIMIT, DecoderKind::Zstd),
    "gzip" | "x-gzip" => (DEFLATE_COMPRESSED_LIMIT, DecoderKind::Gzip),
    "deflate" => (DEFLATE_COMPRESSED_LIMIT, DecoderKind::Deflate),
    other => {
      return err_response(
        StatusCode::UNSUPPORTED_MEDIA_TYPE,
        format!("Unsupported Content-Encoding: {other}"),
      );
    }
  };

  let (mut parts, body) = req.into_parts();
  let compressed = match to_bytes(body, compressed_limit).await {
    Ok(b) => b,
    Err(_) => return err_response(StatusCode::PAYLOAD_TOO_LARGE, "Request body too large".to_string()),
  };

  let decompressed = match decode_capped(kind, &compressed, MAX_DECOMPRESSED) {
    Ok(Some(d)) => d,
    Ok(None) => {
      return err_response(
        StatusCode::PAYLOAD_TOO_LARGE,
        "Decompressed request body too large".to_string(),
      );
    }
    Err(e) => {
      tracing::warn!("[content_decode] {encoding} 解压失败: {e}");
      return err_response(StatusCode::BAD_REQUEST, format!("Failed to decompress {encoding} body"));
    }
  };

  // 剥离 Content-Encoding 与 Content-Length，下游按解压后 body 读取
  parts.headers.remove(header::CONTENT_ENCODING);
  parts.headers.remove(header::CONTENT_LENGTH);
  let req = Request::from_parts(parts, Body::from(decompressed));
  next.run(req).await
}

// OpenAI 风格错误响应（对齐 NestJS 415/413/400 的 { error: { message, type } } 形态）
fn err_response(status: StatusCode, message: String) -> Response {
  (
    status,
    Json(json!({ "error": { "message": message, "type": "invalid_request_error" } })),
  )
    .into_response()
}

// 解压并限制最大输出，超 max 返回 Ok(None)，解压错误返回 Err
fn decode_capped(kind: DecoderKind, input: &[u8], max: usize) -> std::io::Result<Option<Vec<u8>>> {
  let reader: Box<dyn Read + '_> = match kind {
    DecoderKind::Zstd => Box::new(zstd::stream::read::Decoder::new(input)?),
    DecoderKind::Gzip => Box::new(flate2::read::GzDecoder::new(input)),
    DecoderKind::Deflate => Box::new(flate2::read::ZlibDecoder::new(input)),
  };
  let mut out = Vec::new();
  reader.take(max as u64 + 1).read_to_end(&mut out)?;
  if out.len() > max { Ok(None) } else { Ok(Some(out)) }
}
