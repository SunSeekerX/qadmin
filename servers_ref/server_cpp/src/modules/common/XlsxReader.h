// 表格导入读取器 — 把上传的 .xlsx / .xls / .csv 字节串解析为行矩阵（导入用）
// XLSX = ZIP；条目多为 DEFLATE 压缩，用 zlib raw inflate 解压。单元格支持 inlineStr 与 sharedStrings 引用
// XLS = OLE2 复合文档 + BIFF8 二进制，经 libxls 解析（xls_open_buffer，charset=UTF-8）
// CSV = 纯文本，按 RFC 4180 解析（引号转义 ""、字段内逗号/换行、UTF-8 BOM）
// 仅供导入：xlsx 解析 xl/worksheets/sheet1.xml + xl/sharedStrings.xml，按 <row>/<c> 还原二维字符串表

#pragma once

#include <string>
#include <vector>

namespace XlsxReader {

// 解析 xlsx 字节串 → 行矩阵（每行是单元格字符串数组）。解析失败抛 std::runtime_error
std::vector<std::vector<std::string>> parse(const std::string& xlsxBytes);

// 解析 xls(BIFF8) 字节串 → 行矩阵（经 libxls）。解析失败抛 std::runtime_error
std::vector<std::vector<std::string>> parseXls(const std::string& xlsBytes);

// 解析 csv 文本 → 行矩阵（RFC 4180：双引号包裹字段、字段内 "" 转义为 "、字段内逗号/换行；去 UTF-8 BOM）
std::vector<std::vector<std::string>> parseCsv(const std::string& csvBytes);

}  // namespace XlsxReader

