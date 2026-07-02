#include "modules/common/ExcelService.h"

#include <algorithm>

#include "common/ZipWriter.h"

namespace Excel {

namespace {
// XML 转义（inlineStr 文本 + 属性）
std::string xmlEscape(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    switch (c) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      case '\'': out += "&apos;"; break;
      default:
        // 剔除 XML 1.0 非法控制字符（保留 \t \n \r）
        if (static_cast<unsigned char>(c) < 0x20 && c != '\t' && c != '\n' && c != '\r') break;
        out += c;
    }
  }
  return out;
}

// 列号 → Excel 列名（0→A, 25→Z, 26→AA）
std::string colName(int idx) {
  std::string s;
  ++idx;
  while (idx > 0) {
    int rem = (idx - 1) % 26;
    s = static_cast<char>('A' + rem) + s;
    idx = (idx - 1) / 26;
  }
  return s;
}

// JSON 值 → 字符串（数字/布尔/字符串统一字符串化；null→空）
std::string jsonToStr(const Json::Value& v) {
  if (v.isNull()) return "";
  if (v.isString()) return v.asString();
  if (v.isBool()) return v.asBool() ? "true" : "false";
  if (v.isIntegral()) return std::to_string(v.asInt64());
  if (v.isDouble()) {
    std::string s = std::to_string(v.asDouble());
    // 去尾零
    if (s.find('.') != std::string::npos) {
      s.erase(s.find_last_not_of('0') + 1);
      if (!s.empty() && s.back() == '.') s.pop_back();
    }
    return s;
  }
  return "";
}

// 组装 sheet1.xml 的若干行（每行是字符串单元格序列）
std::string buildSheet(const std::vector<std::vector<std::string>>& rows) {
  std::string sd;
  sd += R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>)";
  sd += R"(<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"><sheetData>)";
  for (size_t r = 0; r < rows.size(); ++r) {
    sd += "<row r=\"" + std::to_string(r + 1) + "\">";
    for (size_t c = 0; c < rows[r].size(); ++c) {
      std::string ref = colName(static_cast<int>(c)) + std::to_string(r + 1);
      sd += "<c r=\"" + ref + "\" t=\"inlineStr\"><is><t xml:space=\"preserve\">" + xmlEscape(rows[r][c]) +
            "</t></is></c>";
    }
    sd += "</row>";
  }
  sd += "</sheetData></worksheet>";
  return sd;
}

// 行矩阵 → 完整 XLSX 字节串（固定 4 个 part + sheet）
std::string buildWorkbook(const std::vector<std::vector<std::string>>& rows) {
  std::vector<ZipWriter::Entry> entries;

  entries.push_back({"[Content_Types].xml",
                     R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>)"
                     R"(<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">)"
                     R"(<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>)"
                     R"(<Default Extension="xml" ContentType="application/xml"/>)"
                     R"(<Override PartName="/xl/workbook.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml"/>)"
                     R"(<Override PartName="/xl/worksheets/sheet1.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml"/>)"
                     R"(</Types>)"});

  entries.push_back({"_rels/.rels",
                     R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>)"
                     R"(<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">)"
                     R"(<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="xl/workbook.xml"/>)"
                     R"(</Relationships>)"});

  entries.push_back({"xl/workbook.xml",
                     R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>)"
                     R"(<workbook xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main" xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships">)"
                     R"(<sheets><sheet name="表格1" sheetId="1" r:id="rId1"/></sheets></workbook>)"});

  entries.push_back({"xl/_rels/workbook.xml.rels",
                     R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>)"
                     R"(<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">)"
                     R"(<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet" Target="worksheets/sheet1.xml"/>)"
                     R"(</Relationships>)"});

  entries.push_back({"xl/worksheets/sheet1.xml", buildSheet(rows)});

  return ZipWriter::build(entries);
}
}  // namespace

std::string exportXlsx(const std::vector<Column>& columns, const Json::Value& rows,
                       const std::function<std::vector<DictItem>(const std::string&)>& getDictData) {
  // 预取字典（每个 dictType 一次）
  std::map<std::string, std::vector<DictItem>> dictCache;
  for (const auto& col : columns) {
    if (!col.dictType.empty() && !dictCache.count(col.dictType)) {
      if (!getDictData) throw std::runtime_error("导出缺少字典解析器");
      dictCache[col.dictType] = getDictData(col.dictType);
    }
  }

  std::vector<std::vector<std::string>> matrix;
  // 表头行
  std::vector<std::string> header;
  for (const auto& col : columns) header.push_back(col.name);
  matrix.push_back(header);

  // 数据行
  for (const auto& row : rows) {
    std::vector<std::string> line;
    for (const auto& col : columns) {
      const Json::Value& raw = row.isMember(col.propertyKey) ? row[col.propertyKey] : Json::Value(Json::nullValue);
      std::string cell;
      if (col.separator.size() && raw.isArray()) {
        // 数组按分隔符连接
        for (Json::ArrayIndex i = 0; i < raw.size(); ++i)
          cell += (i ? col.separator : "") + jsonToStr(raw[i]);
      } else {
        cell = jsonToStr(raw);
      }
      // dateFormat：cpp 服务返回的时间已是 UTC 'YYYY-MM-DD HH:MM:SS' 字符串，直接透传（与各 list 端点口径一致）
      if (!col.dictType.empty()) {
        cell = "";
        for (const auto& d : dictCache[col.dictType])
          if (d.value == jsonToStr(raw)) { cell = d.label; break; }
      }
      if (!col.readExp.empty()) {
        auto it = col.readExp.find(cell);
        cell = it != col.readExp.end() ? it->second : "";
      }
      if (!col.suffix.empty()) cell += col.suffix;
      line.push_back(cell);
    }
    matrix.push_back(line);
  }

  return buildWorkbook(matrix);
}

std::string importTemplateXlsx(const std::vector<Column>& columns) {
  std::vector<std::vector<std::string>> matrix;
  std::vector<std::string> keyRow, nameRow;
  for (const auto& col : columns) {
    keyRow.push_back(col.propertyKey);
    nameRow.push_back(col.required ? col.name + "（必填）" : col.name);
  }
  matrix.push_back(keyRow);
  matrix.push_back(nameRow);
  return buildWorkbook(matrix);
}

}  // namespace Excel
