use sea_orm::prelude::Decimal;
use serde::Serializer;

pub fn as_f64<S: Serializer>(val: &Decimal, serializer: S) -> Result<S::Ok, S::Error> {
  let f: f64 = val.to_string().parse().unwrap_or(0.0);
  serializer.serialize_f64(f)
}
