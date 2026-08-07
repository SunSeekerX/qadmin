// MySQL 语句分类（自 llysc server/src/common/sql_statement_utils.ts 摘出 classify 部分）
//
// [人工决策-2026-08-05 10:52:31] 只搬分类判据，不搬 llysc 那边的迁移静态检查与 CH mutation 解析：
// 本项目不做增量迁移（清库重建 init.sql），分类的唯一用途是给「结构漂移检测」看板标注危险语句
// （mon_database.service.ts getSchemaDiff）。
//
// 分类语义：
//   safe      = 纯新增（CREATE、只 ADD 的 ALTER），照做不丢数据
//   dangerous = DROP/TRUNCATE/RENAME，以及带 DROP/MODIFY/CHANGE 的 ALTER —— 可能丢列或改类型丢精度
//   dml       = 数据增删改
//   select    = 查询
//   script    = 会话/预处理类
//   other     = 以上都不是
export type MysqlStatementCategory = 'safe' | 'dangerous' | 'dml' | 'select' | 'script' | 'other'

export const classifyMysqlStatement = (statement: string): MysqlStatementCategory => {
  const head = statement.trimStart()
  if (/^(SET|PREPARE|EXECUTE|DEALLOCATE|DO|USE)\b/i.test(head)) return 'script'
  if (/^(SELECT|WITH|SHOW|EXPLAIN|DESC|DESCRIBE)\b/i.test(head)) return 'select'
  if (/^(DROP|TRUNCATE|RENAME)\b/i.test(head)) return 'dangerous'
  if (/^ALTER\b/i.test(head)) return /\b(DROP|MODIFY|CHANGE)\b/i.test(head) ? 'dangerous' : 'safe'
  if (/^CREATE\b/i.test(head)) return 'safe'
  if (/^(INSERT|UPDATE|DELETE|REPLACE)\b/i.test(head)) return 'dml'
  return 'other'
}
