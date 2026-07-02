use serde::Serialize;
use std::collections::HashMap;

// 通用树结构构建
// 把扁平列表转为树形结构（菜单、部门等）

#[derive(Debug, Clone, Serialize)]
pub struct TreeNode<T: Serialize + Clone> {
  #[serde(flatten)]
  pub data: T,
  pub children: Vec<TreeNode<T>>,
}

pub trait HasParentId {
  fn id(&self) -> i64;
  fn parent_id(&self) -> i64;
}

pub fn build_tree<T: Serialize + Clone + HasParentId>(items: Vec<T>) -> Vec<TreeNode<T>> {
  let mut children_map: HashMap<i64, Vec<T>> = HashMap::new();
  let mut root_items: Vec<T> = Vec::new();

  // 收集所有 ID
  let all_ids: std::collections::HashSet<i64> = items.iter().map(|i| i.id()).collect();

  // 分类：根节点 vs 子节点
  for item in items {
    let pid = item.parent_id();
    if pid == 0 || !all_ids.contains(&pid) {
      root_items.push(item);
    } else {
      children_map.entry(pid).or_default().push(item);
    }
  }

  // 递归构建
  fn build_children<T: Serialize + Clone + HasParentId>(
    parent_id: i64,
    children_map: &mut HashMap<i64, Vec<T>>,
  ) -> Vec<TreeNode<T>> {
    let Some(children) = children_map.remove(&parent_id) else {
      return Vec::new();
    };
    children
      .into_iter()
      .map(|item| {
        let id = item.id();
        let children = build_children(id, children_map);
        TreeNode {
          data: item,
          children,
        }
      })
      .collect()
  }

  root_items
    .into_iter()
    .map(|item| {
      let id = item.id();
      let children = build_children(id, &mut children_map);
      TreeNode {
        data: item,
        children,
      }
    })
    .collect()
}
