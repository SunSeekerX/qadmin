# 树形构造助手，端口 NestJS SharedService.handleTree
# 输入扁平节点数组（含 id / parentId），按程序关联建树（无 DB 关系）
module Tree
  module_function

  # data: Array<Hash>，id_key/parent_id_key 取值字段名，children_key 写入子节点字段名
  # 根节点 = parentId 不在本批 id 集合内的节点
  def build(data, id_key = 'id', parent_id_key = 'parentId', children_key = 'children')
    node_ids = {}
    data.each { |d| node_ids[d[id_key]] = true }
    by_parent = Hash.new { |h, k| h[k] = [] }
    data.each { |d| by_parent[d[parent_id_key]] << d }

    build_children = lambda do |pid, seen|
      by_parent[pid].map do |n|
        nid = n[id_key]
        # 防御：id 为 nil 或已在祖先链中（数据环/自引用）时不再下钻，避免无限递归挂死进程
        kids = (nid.nil? || seen.include?(nid)) ? [] : build_children.call(nid, seen + [nid])
        node = n.dup
        node[children_key] = kids unless kids.empty?
        node
      end
    end

    roots = []
    data.each do |d|
      next if node_ids.key?(d[parent_id_key])

      node = d.dup
      did = d[id_key]
      kids = did.nil? ? [] : build_children.call(did, [did])
      node[children_key] = kids unless kids.empty?
      roots << node
    end
    roots
  end
end
