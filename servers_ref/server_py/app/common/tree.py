# 树构造：对齐 NestJS SharedService.handleTree（按 parentId 组装父子，原地挂 children）
from typing import Any


def handle_tree(data: list[dict], id_key: str = "id", parent_key: str = "parentId", children_key: str = "children") -> list[dict]:
    children_map: dict[Any, list] = {}
    node_ids: dict[Any, dict] = {}
    tree: list[dict] = []
    for d in data:
        pid = d[parent_key]
        children_map.setdefault(pid, []).append(d)
        node_ids[d[id_key]] = d
    for d in data:
        if d[parent_key] not in node_ids:
            tree.append(d)

    def adapt(node: dict) -> None:
        kids = children_map.get(node[id_key])
        if kids:
            node[children_key] = kids
            for child in kids:
                adapt(child)

    for node in tree:
        adapt(node)
    return tree
