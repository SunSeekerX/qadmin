// 自定义 SeaORM 类型，兼容 NestJS TypeORM simple-json
// MySQL 中 simple-json 列实际是 TEXT 类型，存储 JSON.stringify() 的字符串
// 读: TEXT → String → serde_json::from_str → Value
// 写: Value → serde_json::to_string → String → TEXT

use std::ops::Deref;

use sea_orm::entity::prelude::*;
use sea_orm::sea_query::{ArrayType, ColumnType, Nullable, ValueType, ValueTypeErr};
use sea_orm::{TryGetError, TryGetable};
use serde::{Deserialize, Serialize};

#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
#[serde(transparent)]
pub struct JsonText(pub serde_json::Value);

impl Deref for JsonText {
  type Target = serde_json::Value;
  fn deref(&self) -> &Self::Target {
    &self.0
  }
}

impl From<serde_json::Value> for JsonText {
  fn from(v: serde_json::Value) -> Self {
    Self(v)
  }
}

impl From<JsonText> for serde_json::Value {
  fn from(jt: JsonText) -> Self {
    jt.0
  }
}

impl From<JsonText> for sea_orm::Value {
  fn from(jt: JsonText) -> Self {
    sea_orm::Value::String(Some(Box::new(
      serde_json::to_string(&jt.0).unwrap_or_default(),
    )))
  }
}

impl TryGetable for JsonText {
  fn try_get_by<I: sea_orm::ColIdx>(res: &QueryResult, idx: I) -> Result<Self, TryGetError> {
    // 用 Option<String> 检测 NULL，避免 DbErr 类型匹配问题
    let opt_str: Option<String> = res.try_get_by(idx.clone())
      .map_err(|e| TryGetError::DbErr(e))?;
    let s = match opt_str {
      Some(s) => s,
      None => {
        // String 列为 NULL，尝试 bytes（MySQL JSON 列）
        let opt_bytes: Option<Vec<u8>> = res.try_get_by(idx)
          .map_err(|e| TryGetError::DbErr(e))?;
        match opt_bytes {
          Some(b) => String::from_utf8(b)
            .map_err(|e| TryGetError::DbErr(DbErr::Custom(e.to_string())))?,
          None => return Err(TryGetError::Null("JsonText".to_string())),
        }
      }
    };
    let v =
      serde_json::from_str(&s).map_err(|e| TryGetError::DbErr(DbErr::Custom(e.to_string())))?;
    Ok(JsonText(v))
  }
}

impl ValueType for JsonText {
  fn try_from(v: sea_orm::Value) -> Result<Self, ValueTypeErr> {
    match v {
      sea_orm::Value::String(Some(s)) => serde_json::from_str::<serde_json::Value>(&s)
        .map(JsonText)
        .map_err(|_| ValueTypeErr),
      sea_orm::Value::Bytes(Some(b)) => {
        let s = String::from_utf8(b.to_vec()).map_err(|_| ValueTypeErr)?;
        serde_json::from_str::<serde_json::Value>(&s)
          .map(JsonText)
          .map_err(|_| ValueTypeErr)
      }
      _ => Err(ValueTypeErr),
    }
  }

  fn type_name() -> String {
    "JsonText".to_string()
  }

  fn array_type() -> ArrayType {
    ArrayType::String
  }

  fn column_type() -> ColumnType {
    ColumnType::Text
  }
}

impl Nullable for JsonText {
  fn null() -> sea_orm::Value {
    sea_orm::Value::String(None)
  }
}
