# 手写原始 SQL 执行封装：prepared_statements=false 下 exec_* 不再替换 ? 占位符 binds，
# 故用 sanitize_sql_array 预先把 binds 内联进 SQL 再执行（值经 AR quote 转义，防注入）。
# 注意：LIMIT/OFFSET 等语法上必须为裸整数的位置不可用 binds（quote 会加引号致语法错），
# 调用方直接用 .to_i 内联，不经此封装。
module RawSql
  module_function

  def conn = ActiveRecord::Base.connection

  # 内联 binds：无 binds 直接返回原 SQL，有则 sanitize_sql_array 转义内联
  def inline(sql, binds)
    binds.empty? ? sql : ActiveRecord::Base.sanitize_sql_array([sql, *binds])
  end

  def query(sql, binds = []) = conn.exec_query(inline(sql, binds), 'SQL').to_a

  def query_one(sql, binds = []) = conn.exec_query(inline(sql, binds), 'SQL').first

  def delete(sql, binds = []) = conn.exec_delete(inline(sql, binds), 'SQL')

  def insert(sql, binds = []) = conn.exec_insert(inline(sql, binds), 'SQL')
end
