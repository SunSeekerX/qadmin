#include "modules/common/XlsxReader.h"

#include <xls.h>
#include <zlib.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <regex>
#include <stdexcept>

namespace XlsxReader {

namespace {
uint16_t rd16(const std::string& d, size_t p) {
  return static_cast<uint8_t>(d[p]) | (static_cast<uint8_t>(d[p + 1]) << 8);
}
uint32_t rd32(const std::string& d, size_t p) {
  return static_cast<uint8_t>(d[p]) | (static_cast<uint8_t>(d[p + 1]) << 8) |
         (static_cast<uint8_t>(d[p + 2]) << 16) | (static_cast<uint32_t>(static_cast<uint8_t>(d[p + 3])) << 24);
}

// raw DEFLATE 解压（ZIP 条目无 zlib 头，windowBits 取负）
std::string inflateRaw(const std::string& comp, uint32_t rawSize) {
  if (comp.empty()) return "";
  z_stream zs;
  std::memset(&zs, 0, sizeof(zs));
  if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) throw std::runtime_error("inflateInit2 失败");
  zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(comp.data()));
  zs.avail_in = static_cast<uInt>(comp.size());
  std::string out;
  out.resize(rawSize ? rawSize : comp.size() * 4 + 1024);
  zs.next_out = reinterpret_cast<Bytef*>(&out[0]);
  zs.avail_out = static_cast<uInt>(out.size());
  int ret;
  while ((ret = inflate(&zs, Z_NO_FLUSH)) == Z_OK) {
    if (zs.avail_out == 0) {
      size_t old = out.size();
      out.resize(old * 2);
      zs.next_out = reinterpret_cast<Bytef*>(&out[old]);
      zs.avail_out = static_cast<uInt>(out.size() - old);
    }
  }
  inflateEnd(&zs);
  if (ret != Z_STREAM_END) throw std::runtime_error("inflate 失败");
  out.resize(zs.total_out);
  return out;
}

// 解析 ZIP 中央目录 → {entryName: 解压后内容}（仅 STORE/DEFLATE）
std::map<std::string, std::string> unzip(const std::string& data) {
  std::map<std::string, std::string> files;
  // 找 EOCD（0x06054b50），从末尾回扫
  if (data.size() < 22) throw std::runtime_error("非法 zip");
  size_t eocd = std::string::npos;
  for (size_t i = data.size() - 22; ; --i) {
    if (rd32(data, i) == 0x06054b50u) { eocd = i; break; }
    if (i == 0) break;
  }
  if (eocd == std::string::npos) throw std::runtime_error("zip EOCD 未找到");
  uint16_t count = rd16(data, eocd + 10);
  uint32_t cdOffset = rd32(data, eocd + 16);

  size_t p = cdOffset;
  for (uint16_t i = 0; i < count; ++i) {
    if (p + 46 > data.size() || rd32(data, p) != 0x02014b50u) break;
    uint16_t method = rd16(data, p + 10);
    uint32_t compSize = rd32(data, p + 20);
    uint32_t rawSize = rd32(data, p + 24);
    uint16_t nameLen = rd16(data, p + 28);
    uint16_t extraLen = rd16(data, p + 30);
    uint16_t commentLen = rd16(data, p + 32);
    uint32_t localOffset = rd32(data, p + 42);
    std::string name = data.substr(p + 46, nameLen);
    p += 46 + nameLen + extraLen + commentLen;

    // 本地文件头：偏移 + 30 + nameLen + extraLen 才是数据起点
    if (localOffset + 30 > data.size() || rd32(data, localOffset) != 0x04034b50u) continue;
    uint16_t lnameLen = rd16(data, localOffset + 26);
    uint16_t lextraLen = rd16(data, localOffset + 28);
    size_t dataStart = localOffset + 30 + lnameLen + lextraLen;
    std::string comp = data.substr(dataStart, compSize);
    if (method == 0) files[name] = comp;                       // STORE
    else if (method == 8) files[name] = inflateRaw(comp, rawSize);  // DEFLATE
  }
  return files;
}

std::string xmlUnescape(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size();) {
    if (s[i] == '&') {
      if (s.compare(i, 5, "&amp;") == 0) { out += '&'; i += 5; continue; }
      if (s.compare(i, 4, "&lt;") == 0) { out += '<'; i += 4; continue; }
      if (s.compare(i, 4, "&gt;") == 0) { out += '>'; i += 4; continue; }
      if (s.compare(i, 6, "&quot;") == 0) { out += '"'; i += 6; continue; }
      if (s.compare(i, 6, "&apos;") == 0) { out += '\''; i += 6; continue; }
    }
    out += s[i++];
  }
  return out;
}

// Excel 列坐标（如 r="AB12"）→ 0-based 列索引（AB→27）。无字母前缀返回 -1
int colIndexFromRef(const std::string& ref) {
  int idx = 0;
  bool any = false;
  for (char ch : ref) {
    if (ch >= 'A' && ch <= 'Z') {
      idx = idx * 26 + (ch - 'A' + 1);
      any = true;
    } else if (ch >= 'a' && ch <= 'z') {
      idx = idx * 26 + (ch - 'a' + 1);
      any = true;
    } else {
      break;  // 遇到行号数字即停
    }
  }
  return any ? idx - 1 : -1;
}

// 收集某 XML 内所有 <t>...</t> 文本（sharedStrings：每个 <si> 内 <t> 拼接）
std::vector<std::string> parseSharedStrings(const std::string& xml) {
  std::vector<std::string> result;
  std::regex siRe(R"(<si>([\s\S]*?)</si>)");
  std::regex tRe(R"(<t[^>]*>([\s\S]*?)</t>)");
  auto begin = std::sregex_iterator(xml.begin(), xml.end(), siRe);
  for (auto it = begin; it != std::sregex_iterator(); ++it) {
    std::string si = (*it)[1];
    std::string text;
    auto tb = std::sregex_iterator(si.begin(), si.end(), tRe);
    for (auto t = tb; t != std::sregex_iterator(); ++t) text += (*t)[1].str();
    result.push_back(xmlUnescape(text));
  }
  return result;
}
}  // namespace

std::vector<std::vector<std::string>> parse(const std::string& xlsxBytes) {
  auto files = unzip(xlsxBytes);
  // sharedStrings（可选）
  std::vector<std::string> shared;
  auto ssIt = files.find("xl/sharedStrings.xml");
  if (ssIt != files.end()) shared = parseSharedStrings(ssIt->second);

  // 首个 worksheet（优先 sheet1.xml，否则任意 worksheets/*.xml）
  std::string sheet;
  auto s1 = files.find("xl/worksheets/sheet1.xml");
  if (s1 != files.end()) sheet = s1->second;
  else
    for (const auto& [name, content] : files)
      if (name.rfind("xl/worksheets/", 0) == 0 && name.size() > 4 && name.substr(name.size() - 4) == ".xml") {
        sheet = content;
        break;
      }
  if (sheet.empty()) throw std::runtime_error("xlsx 无 worksheet");

  std::vector<std::vector<std::string>> rows;
  std::regex rowRe(R"(<row[^>]*>([\s\S]*?)</row>)");
  // 单元格：捕获整个开标签属性串(1) + 标签体(2)；兼容自闭合 <c .../>（体为空）
  std::regex cellRe(R"(<c\b([^>]*?)(?:/>|>([\s\S]*?)</c>))");
  std::regex rAttrRe(R"(\br="([A-Za-z]+)\d+")");
  std::regex tAttrRe(R"RE(\bt="([^"]*)")RE");
  std::regex isTRe(R"(<t[^>]*>([\s\S]*?)</t>)");
  std::regex vRe(R"(<v>([\s\S]*?)</v>)");

  auto rb = std::sregex_iterator(sheet.begin(), sheet.end(), rowRe);
  for (auto r = rb; r != std::sregex_iterator(); ++r) {
    std::string rowXml = (*r)[1];
    std::vector<std::string> cells;
    int autoCol = 0;  // 无 r= 坐标时按出现顺序兜底
    auto cb = std::sregex_iterator(rowXml.begin(), rowXml.end(), cellRe);
    for (auto c = cb; c != std::sregex_iterator(); ++c) {
      std::string attrs = (*c)[1];
      std::string body = (*c)[2];  // 自闭合时为空
      // 解析列坐标：优先 r="A1"，否则用出现顺序
      int col = autoCol;
      std::smatch rm;
      if (std::regex_search(attrs, rm, rAttrRe)) {
        int ci = colIndexFromRef(rm[1]);
        if (ci >= 0) col = ci;
      }
      // 解析单元格类型
      std::string type;
      std::smatch tm;
      if (std::regex_search(attrs, tm, tAttrRe)) type = tm[1];

      std::string value;
      if (type == "inlineStr") {
        std::smatch m;
        if (std::regex_search(body, m, isTRe)) value = xmlUnescape(m[1]);
      } else {
        std::smatch m;
        if (std::regex_search(body, m, vRe)) {
          std::string v = m[1];
          if (type == "s") {  // sharedStrings 引用（索引）
            try {
              size_t idx = static_cast<size_t>(std::stoul(v));
              value = idx < shared.size() ? shared[idx] : "";
            } catch (...) {
              value = "";
            }
          } else {
            value = xmlUnescape(v);  // 数字/布尔等直接取字面
          }
        }
      }
      // 按列索引落位，省略的中间列补空串（防止字段左移错位）
      if (static_cast<int>(cells.size()) <= col) cells.resize(col + 1, "");
      cells[col] = value;
      autoCol = col + 1;
    }
    rows.push_back(cells);
  }
  return rows;
}

// CSV 解析（RFC 4180）：逗号分隔；双引号包裹的字段内可含逗号/换行，字段内 "" 表示一个 "。去 UTF-8 BOM
std::vector<std::vector<std::string>> parseCsv(const std::string& csvBytes) {
  std::string s = csvBytes;
  // 去 UTF-8 BOM
  if (s.size() >= 3 && static_cast<unsigned char>(s[0]) == 0xEF && static_cast<unsigned char>(s[1]) == 0xBB &&
      static_cast<unsigned char>(s[2]) == 0xBF)
    s = s.substr(3);

  std::vector<std::vector<std::string>> rows;
  std::vector<std::string> row;
  std::string field;
  bool inQuotes = false;
  bool rowHasData = false;  // 区分真实空行与文件尾换行
  auto endField = [&]() {
    row.push_back(field);
    field.clear();
  };
  auto endRow = [&]() {
    endField();
    rows.push_back(row);
    row.clear();
    rowHasData = false;
  };
  for (size_t i = 0; i < s.size(); ++i) {
    char c = s[i];
    if (inQuotes) {
      if (c == '"') {
        if (i + 1 < s.size() && s[i + 1] == '"') { field += '"'; ++i; }  // 转义 ""
        else inQuotes = false;
      } else {
        field += c;
      }
      continue;
    }
    if (c == '"') { inQuotes = true; rowHasData = true; continue; }
    if (c == ',') { endField(); rowHasData = true; continue; }
    if (c == '\r') continue;  // 吞掉 CR（CRLF）
    if (c == '\n') { endRow(); continue; }
    field += c;
    rowHasData = true;
  }
  // 收尾：最后一行无换行结尾时补上（仅当有内容）
  if (rowHasData || !field.empty() || !row.empty()) endRow();
  return rows;
}

namespace {
// 数字单元格 → 字符串：整数去小数尾、小数去尾零（与 xlsx 数字字面口径一致）
std::string numToStr(double d) {
  if (d == static_cast<double>(static_cast<long long>(d))) return std::to_string(static_cast<long long>(d));
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.15g", d);
  return buf;
}
}  // namespace

// 解析 xls(BIFF8) 字节串 → 行矩阵（经 libxls，首个 sheet）。失败抛 std::runtime_error
std::vector<std::vector<std::string>> parseXls(const std::string& xlsBytes) {
  using namespace xls;  // libxls 在 C++ 下把 API/类型包进 namespace xls（见 xls.h #ifdef __cplusplus）
  xls_error_t err = LIBXLS_OK;
  xlsWorkBook* wb = xls_open_buffer(reinterpret_cast<const unsigned char*>(xlsBytes.data()), xlsBytes.size(),
                                    "UTF-8", &err);
  if (!wb || err != LIBXLS_OK) {
    if (wb) xls_close_WB(wb);
    throw std::runtime_error(std::string("xls 打开失败: ") + xls_getError(err));
  }
  xlsWorkSheet* ws = xls_getWorkSheet(wb, 0);
  if (!ws) { xls_close_WB(wb); throw std::runtime_error("xls 无 worksheet"); }
  if (xls_parseWorkSheet(ws) != LIBXLS_OK) {
    xls_close_WS(ws);
    xls_close_WB(wb);
    throw std::runtime_error("xls 解析 worksheet 失败");
  }

  std::vector<std::vector<std::string>> rows;
  WORD lastRow = ws->rows.lastrow;
  WORD lastCol = ws->rows.lastcol;
  for (WORD r = 0; r <= lastRow; ++r) {
    std::vector<std::string> line;
    line.reserve(lastCol + 1);
    for (WORD c = 0; c <= lastCol; ++c) {
      xlsCell* cell = xls_cell(ws, r, c);
      std::string value;
      // 不按可见性过滤（node-xlsx 读内容不看隐藏；隐藏列填值也须导入）
      if (cell) {
        switch (cell->id) {
          case XLS_RECORD_LABELSST:
          case XLS_RECORD_LABEL:
          case XLS_RECORD_RSTRING:
            // 文本：str 已是 UTF-8
            if (cell->str) value = cell->str;
            break;
          case XLS_RECORD_FORMULA:
          case XLS_RECORD_FORMULA_ALT:
            // 公式：字符串结果由后续 STRING 记录回填 str；数值结果 libxls 经 xls_getfcell 填 str，
            // 但跨版本不保证，故 str 指针为空时才回退到数值字段 d（空字符串公式结果应保留为空串）
            if (cell->str) value = cell->str;
            else value = numToStr(cell->d);
            break;
          case XLS_RECORD_NUMBER:
          case XLS_RECORD_RK:
          case XLS_RECORD_MULRK:
            value = numToStr(cell->d);
            break;
          default:
            // BLANK/MULBLANK/BOOLERR 等：优先 str，否则空
            if (cell->str) value = cell->str;
            break;
        }
      }
      line.push_back(value);
    }
    rows.push_back(line);
  }
  xls_close_WS(ws);
  xls_close_WB(wb);
  return rows;
}

}  // namespace XlsxReader
