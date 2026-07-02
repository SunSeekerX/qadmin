use serde::Deserialize;
use serde::de::Deserializer;

fn deserialize_optional_u64_from_string<'de, D>(deserializer: D) -> Result<Option<u64>, D::Error>
where
  D: Deserializer<'de>,
{
  #[derive(Deserialize)]
  #[serde(untagged)]
  enum StringOrNum {
    Num(i64),
    Str(String),
  }
  let opt: Option<StringOrNum> = Option::deserialize(deserializer)?;
  match opt {
    None => Ok(None),
    Some(StringOrNum::Num(n)) => {
      if n < 0 { Ok(None) } else { Ok(Some(n as u64)) }
    }
    Some(StringOrNum::Str(s)) => Ok(s.parse::<u64>().ok()),
  }
}

#[derive(Debug, Clone, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct PaginationParams {
  #[serde(default, deserialize_with = "deserialize_optional_u64_from_string")]
  pub page_num: Option<u64>,
  #[serde(default, deserialize_with = "deserialize_optional_u64_from_string")]
  pub page_size: Option<u64>,
  pub order_by_column: Option<String>,
  pub is_asc: Option<String>,
}

impl PaginationParams {
  pub fn page_num(&self) -> u64 {
    self.page_num.unwrap_or(1).max(1)
  }

  pub fn page_size(&self) -> u64 {
    self.page_size.unwrap_or(10).clamp(1, 500)
  }

  pub fn offset(&self) -> u64 {
    (self.page_num() - 1) * self.page_size()
  }

  pub fn limit(&self) -> u64 {
    self.page_size()
  }

  pub fn is_asc(&self) -> bool {
    self.is_asc.as_deref().map(|v| v == "asc").unwrap_or(true)
  }
}

// 时间范围查询参数
#[derive(Debug, Clone, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct TimeRangeParams {
  pub begin_time: Option<String>,
  pub end_time: Option<String>,
}
