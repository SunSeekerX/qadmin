// Excel(XLSX) 导出服务 — 行为对齐 NestJS common/excel.service.ts 的 export/importTemplate
// C++ 无装饰器反射：列配置由调用方显式传入（name + 可选 dict/dateFormat/readConverter/separator/suffix）
// XLSX = ZIP(若干 XML part)，复用 ZipWriter(STORE)。所有单元格按 inlineStr 写出（数字/字符串统一字符串化，最简且合法）
// 仅做导出 + 导入模板（两行：propertyKey 行 + 中文名[必填]行），对齐 NestJS formatExport/formatImport

#pragma once

#include <json/json.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace Excel {

// 字典项 {dictValue, dictLabel}（对齐 NestJS DictDataItem）
struct DictItem {
  std::string value;
  std::string label;
};

// 一列的导出配置（对齐 NestJS ExcelOption 的导出相关字段）
struct Column {
  std::string propertyKey;                       // 数据字段名（JSON key）
  std::string name;                              // 中文表头
  std::string dictType;                          // 非空则按字典翻译 value→label
  std::string dateFormat;                        // 非空则按该格式格式化（值为 UTC datetime 字符串）
  std::map<std::string, std::string> readExp;    // readConverterExp：value→展示文案
  std::string separator;                         // 数组用分隔符连接
  std::string suffix;                            // 追加后缀
  bool required = false;                          // 导入模板用：必填标注
};

// 导出：列配置 + 行数据(JSON 对象数组) → XLSX 字节串
// getDictData：dictType → 字典项列表（仅当某列有 dictType 时调用；可空）
std::string exportXlsx(const std::vector<Column>& columns, const Json::Value& rows,
                       const std::function<std::vector<DictItem>(const std::string&)>& getDictData = nullptr);

// 导入模板：两行（propertyKey 行 + 中文名[必填] 行）→ XLSX 字节串
std::string importTemplateXlsx(const std::vector<Column>& columns);

}  // namespace Excel
