// 代码生成服务 — raw SQL，单例。从 DB schema 导入表元数据 → 配置 → 生成 CRUD 代码 → 批量 ZIP
// 逐行对齐 NestJS gen.service.ts + server_php GenService.php（产物模板换成 C++ 见 GenTemplates.h）
// gen_table / gen_table_column 非租户表，无 ORM 关系，information_schema 走参数化 SQL

#pragma once

#include <json/json.h>

#include <string>
#include <vector>

class GenService {
 public:
  static GenService& instance();

  // 已导入的生成表分页（rows + total）
  Json::Value list(const std::string& tableName, const std::string& tableComment, long skip, long take);
  // 数据库中尚未导入的表（读 information_schema，手动分页；take 缺省回退 10）
  Json::Value listDbTables(const std::string& tableName, const std::string& tableComment, long skip, long take);
  // 表 + 字段详情（columns 按 sort ASC）
  Json::Value getInfo(long tableId);
  // 导入表（建 gen_table + gen_table_column）
  void importTables(const std::vector<std::string>& tableNames);
  // 修改生成配置（表 + 字段）
  void update(const Json::Value& dto);
  // 删除生成配置（表 + 字段）
  void remove(const std::vector<long>& tableIds);
  // 预览：{ 相对路径: 源码 }
  Json::Value preview(long tableId);
  // 生成到磁盘：gen_type=1 写 genPath，否则写 codegen-output/<业务名>，返回 { path }
  Json::Value genCode(const std::string& tableName);
  // 批量生成：多表代码打包成 ZIP 字节串
  std::string batchGenCode(const std::vector<std::string>& tableNames);
  // 同步数据库：新增列补入，删除列移除，已有列配置保留
  void synchDb(const std::string& tableName);

 private:
  GenService() = default;
  std::string dbName() const;
  // 读某表列结构（information_schema）→ JSON 数组
  Json::Value readDbColumns(const std::string& tableName);
  // gen_table_column 行（camelCase）按 sort ASC
  Json::Value findColumns(long tableId);
};
