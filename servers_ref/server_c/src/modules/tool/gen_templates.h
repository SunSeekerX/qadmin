// 代码生成模板（纯函数）：gen_table 行 + 列 → 各产物源码字符串
// 产物面向本仓 server_c 技术栈：C 后端骨架 + Vue3/ElementPlus 前端 + 菜单 SQL
// C 后端输出对齐当前目录分层：
//   module_name != biz -> src/modules/<module>/db_<biz>.h|.c + <biz>.c
//   module_name == biz -> src/modules_biz/<biz>/db_<biz>.h|.c + <biz>.c
// 复杂边角（树表/子表/字典联动/导入导出）记 knownGap，核心单表 CRUD 完整
#ifndef QADMIN_GEN_TEMPLATES_H
#define QADMIN_GEN_TEMPLATES_H

#include "modules/tool/db_gen.h"

// 渲染全部产物为 { 相对路径: 源码 } 的 JSON 对象串（cJSON object），供 preview 直接返回 + 下载遍历
// columns 为已 load 的列数组，n_cols 数量。返回 malloc 串，调用方 free
char *gen_render_all_json(const gen_table_t *table, const gen_column_t *columns, int n_cols);

#endif
