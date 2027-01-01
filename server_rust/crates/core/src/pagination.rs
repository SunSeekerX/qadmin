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

pub const MIN_PAGE_SIZE: u64 = 1;
pub const DEFAULT_PAGE_SIZE: u64 = 10;
pub const MAX_PAGE_SIZE: u64 = 1000;
pub const DEFAULT_PAGE_SIZES: &[i32] = &[10, 20, 30, 50, 100, 200, 300, 500, 1000];

impl PaginationParams {
  pub fn page_num(&self) -> u64 {
    self.page_num.unwrap_or(1).max(1)
  }

  pub fn page_size(&self) -> u64 {
    self
      .page_size
      .unwrap_or(DEFAULT_PAGE_SIZE)
      .clamp(MIN_PAGE_SIZE, MAX_PAGE_SIZE)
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

// 逗号分隔 ID 字符串解析为 Vec<i64>
pub fn split_ids(s: &str) -> Vec<i64> {
  s.split(',').filter_map(|p| p.trim().parse().ok()).collect()
}

// 时间范围查询参数
#[derive(Debug, Clone, Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct TimeRangeParams {
  pub begin_time: Option<String>,
  pub end_time: Option<String>,
}

#[cfg(test)]
mod tests {
  use std::collections::HashSet;

  use super::*;

  fn paginate_ids(total: usize, page_size: u64) -> Vec<Vec<usize>> {
    let ids: Vec<usize> = (1..=total).collect();
    let total_pages = total.div_ceil(page_size as usize);
    (1..=total_pages)
      .map(|page_num| {
        let params = PaginationParams {
          page_num: Some(page_num as u64),
          page_size: Some(page_size),
          order_by_column: None,
          is_asc: None,
        };
        let offset = params.offset() as usize;
        let limit = params.limit() as usize;
        ids.iter().skip(offset).take(limit).copied().collect()
      })
      .collect()
  }

  #[test]
  fn supports_1000_page_size_without_silent_truncation() {
    for (total, expected_counts) in [
      (501usize, vec![501usize]),
      (1000usize, vec![1000usize]),
      (1200usize, vec![1000usize, 200usize]),
    ] {
      let pages = paginate_ids(total, 1000);
      let counts: Vec<usize> = pages.iter().map(Vec::len).collect();
      assert_eq!(counts, expected_counts, "total={total} at page_size=1000");

      let mut seen = HashSet::new();
      for id in pages.into_iter().flatten() {
        assert!(seen.insert(id), "duplicate id {id}");
      }
      assert_eq!(seen.len(), total, "missing ids for total={total}");
    }

    // 切回 500 档检查页界
    let pages_500 = paginate_ids(1200, 500);
    let counts_500: Vec<usize> = pages_500.iter().map(Vec::len).collect();
    assert_eq!(counts_500, vec![500, 500, 200]);
    let unique_500: HashSet<usize> = pages_500.into_iter().flatten().collect();
    assert_eq!(unique_500.len(), 1200);
  }

  #[test]
  fn clamps_bounds_consistently() {
    let over = PaginationParams {
      page_num: Some(2),
      page_size: Some(2000),
      order_by_column: None,
      is_asc: None,
    };
    assert_eq!(over.page_size(), MAX_PAGE_SIZE);
    assert_eq!(over.limit(), 1000);
    assert_eq!(over.offset(), 1000);

    let zero = PaginationParams {
      page_num: Some(0),
      page_size: Some(0),
      order_by_column: None,
      is_asc: None,
    };
    assert_eq!(zero.page_num(), 1);
    assert_eq!(zero.page_size(), 1);
    assert_eq!(zero.offset(), 0);
  }
}
