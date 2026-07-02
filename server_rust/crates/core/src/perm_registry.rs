// 全局路由元数据注册表
// middleware（如 role_guard、operation_log）无法通过 Extension 读取 per-route RouteMetadata
// （因为 Extension 由内层 route_layer 注入，外层 middleware 执行时尚未设置）。
// 本模块提供基于 MatchedPath 的全局查找：启动时各模块注册元数据，运行时按 "METHOD path_pattern" 查找。

use std::collections::HashMap;
use std::sync::LazyLock;
use std::sync::RwLock;

use crate::auth::RouteMetadata;

static REGISTRY: LazyLock<RwLock<HashMap<String, RouteMetadata>>> =
  LazyLock::new(|| RwLock::new(HashMap::new()));

// 构造 registry key："METHOD /path/pattern"
pub fn make_key(method: &str, path: &str) -> String {
  format!("{} {}", method, path)
}

// 批量注册（启动时调用，各模块一次性灌入）
pub fn register_all(entries: Vec<(String, RouteMetadata)>) {
  let mut map = REGISTRY.write().unwrap();
  for (key, meta) in entries {
    map.insert(key, meta);
  }
}

// 注册一组路由共享同一份元数据（典型：一组 GET/POST/PUT/DELETE 路径共用相同权限和日志选项）
pub fn register_group(methods_paths: &[(&str, &str)], meta: RouteMetadata) {
  let mut map = REGISTRY.write().unwrap();
  for &(method, path) in methods_paths {
    map.insert(make_key(method, path), meta.clone());
  }
}

// 运行时查找
pub fn lookup(key: &str) -> Option<RouteMetadata> {
  REGISTRY.read().unwrap().get(key).cloned()
}
