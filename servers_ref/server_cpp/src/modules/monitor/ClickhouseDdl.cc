#include "modules/monitor/ClickhouseDdl.h"

#include <algorithm>
#include <cctype>
#include <regex>

namespace ChDdl {

namespace {
std::string trim(const std::string& s) {
  size_t a = s.find_first_not_of(" \t\r\n");
  if (a == std::string::npos) return "";
  size_t b = s.find_last_not_of(" \t\r\n");
  return s.substr(a, b - a + 1);
}
std::string toLower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
  return s;
}
// 全部替换连续空白为单空格
std::string collapseSpaces(const std::string& s) {
  std::string out;
  bool inSpace = false;
  for (char c : s) {
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
      if (!inSpace) out += ' ';
      inSpace = true;
    } else {
      out += c;
      inSpace = false;
    }
  }
  return out;
}
}  // namespace

// ===== splitSqlStatements（逐字对齐 NestJS 状态机）=====
std::vector<std::string> splitSqlStatements(const std::string& sql) {
  std::vector<std::string> statements;
  std::string current;
  bool inSingleQuote = false, inDoubleQuote = false, inBacktick = false, inLineComment = false, inBlockComment = false;

  for (size_t i = 0; i < sql.size(); ++i) {
    char ch = sql[i];
    char next = i + 1 < sql.size() ? sql[i + 1] : '\0';

    if (inLineComment) {
      if (ch == '\n') inLineComment = false;
      continue;
    }
    if (inBlockComment) {
      if (ch == '*' && next == '/') { ++i; inBlockComment = false; }
      continue;
    }
    if (inSingleQuote) {
      current += ch;
      if (ch == '\\') { current += next ? std::string(1, next) : ""; ++i; }
      else if (ch == '\'' && next == '\'') { current += '\''; ++i; }
      else if (ch == '\'') inSingleQuote = false;
      continue;
    }
    if (inDoubleQuote) {
      current += ch;
      if (ch == '"') inDoubleQuote = false;
      continue;
    }
    if (inBacktick) {
      current += ch;
      if (ch == '`') inBacktick = false;
      continue;
    }

    if (ch == '-' && next == '-') { inLineComment = true; ++i; continue; }
    if (ch == '/' && next == '*') { inBlockComment = true; ++i; continue; }
    if (ch == '\'') { inSingleQuote = true; current += ch; continue; }
    if (ch == '"') { inDoubleQuote = true; current += ch; continue; }
    if (ch == '`') { inBacktick = true; current += ch; continue; }

    if (ch == ';') {
      std::string t = trim(current);
      if (!t.empty()) statements.push_back(t);
      current.clear();
      continue;
    }
    current += ch;
  }
  std::string t = trim(current);
  if (!t.empty()) statements.push_back(t);
  return statements;
}

std::string extractTargetDatabase(const std::string& sql) {
  std::smatch m;
  if (std::regex_search(sql, m, std::regex(R"(CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\.)", std::regex::icase)))
    return m[1];
  if (std::regex_search(sql, m, std::regex(R"(ALTER\s+TABLE\s+(\w+)\.)", std::regex::icase))) return m[1];
  if (std::regex_search(sql, m,
                        std::regex(R"(CREATE\s+MATERIALIZED\s+VIEW\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\.)",
                                   std::regex::icase)))
    return m[1];
  return "";
}

// ===== stripLineComments（保留引号内 -- ）=====
namespace {
std::string stripLineComments(const std::string& sql) {
  std::string result;
  bool inQuote = false;
  size_t i = 0;
  while (i < sql.size()) {
    char ch = sql[i];
    if (inQuote) {
      result += ch;
      if (ch == '\'' && i + 1 < sql.size() && sql[i + 1] == '\'') { result += '\''; i += 2; continue; }
      if (ch == '\'') inQuote = false;
      ++i;
      continue;
    }
    if (ch == '\'') { inQuote = true; result += ch; ++i; continue; }
    if (ch == '-' && i + 1 < sql.size() && sql[i + 1] == '-') {
      size_t nl = sql.find('\n', i);
      i = nl == std::string::npos ? sql.size() : nl;
      continue;
    }
    result += ch;
    ++i;
  }
  return result;
}

// ===== parseColumnDef =====
bool parseColumnDef(const std::string& line, ParsedColumn& out) {
  std::string trimmed = trim(line);
  if (trimmed.empty()) return false;

  std::smatch nm;
  if (!std::regex_search(trimmed, nm, std::regex(R"(^`?(\w+)`?\s+)"))) return false;
  out.name = nm[1];
  size_t pos = nm[0].length();

  std::string type;
  int depth = 0;
  while (pos < trimmed.size()) {
    char ch = trimmed[pos];
    if (ch == '(') depth++;
    if (ch == ')') depth--;
    if (ch == ' ' && depth == 0) break;
    type += ch;
    ++pos;
  }
  if (type.empty()) return false;
  out.type = type;

  out.defaultKind = "";
  out.defaultExpression = "";
  std::string rest = trim(trimmed.substr(pos));
  std::smatch dm;
  if (std::regex_search(rest, dm, std::regex(R"(^(DEFAULT|MATERIALIZED|ALIAS)\s+)", std::regex::icase))) {
    out.defaultKind = toLower(dm[1].str());
    std::transform(out.defaultKind.begin(), out.defaultKind.end(), out.defaultKind.begin(),
                   [](unsigned char c) { return std::toupper(c); });
    std::string expr = rest.substr(dm[0].length());
    expr = std::regex_replace(expr, std::regex(R"(\s+AFTER\s+\S+\s*$)", std::regex::icase), "");
    expr = std::regex_replace(expr, std::regex(R"(\s+COMMENT\s+'(?:[^'\\]|\\.)*'\s*$)", std::regex::icase), "");
    out.defaultExpression = trim(expr);
  }
  return true;
}

std::vector<ParsedColumn> parseCreateTableColumns(const std::string& sql) {
  std::vector<ParsedColumn> cols;
  size_t bodyStart = sql.find('(');
  if (bodyStart == std::string::npos) return cols;

  int depth = 1;
  size_t i = bodyStart + 1;
  while (i < sql.size() && depth > 0) {
    char ch = sql[i];
    if (ch == '\'') { ++i; while (i < sql.size() && sql[i] != '\'') ++i; ++i; continue; }
    if (ch == '(') depth++;
    if (ch == ')') depth--;
    ++i;
  }
  std::string rawBody = sql.substr(bodyStart + 1, (i - 1) - (bodyStart + 1));
  std::string body = stripLineComments(rawBody);

  std::vector<std::string> parts;
  std::string current;
  depth = 0;
  for (char ch : body) {
    if (ch == '(') depth++;
    if (ch == ')') depth--;
    if (ch == ',' && depth == 0) { parts.push_back(trim(current)); current.clear(); }
    else current += ch;
  }
  if (!trim(current).empty()) parts.push_back(trim(current));

  for (const auto& p : parts) {
    ParsedColumn c;
    if (parseColumnDef(p, c)) cols.push_back(c);
  }
  return cols;
}

std::string extractEngineFullFromDdl(const std::string& sql) {
  std::smatch m;
  if (std::regex_search(sql, m, std::regex(R"(\)\s*ENGINE\s*=\s*(\w+(?:\([^)]*\))?))", std::regex::icase)))
    return m[1];
  return "";
}

// extractClauseBetween：ENGINE 之后从 startKeyword 取到最近的 stopKeyword
std::string extractClauseBetween(const std::string& sql, const std::string& startKeyword,
                                 const std::vector<std::string>& stopKeywords) {
  std::smatch em;
  if (!std::regex_search(sql, em, std::regex(R"(\)\s*ENGINE\b)", std::regex::icase))) return "";
  std::string afterEngine = sql.substr(em.position(0));

  std::smatch sm;
  if (!std::regex_search(afterEngine, sm, std::regex("\\b" + startKeyword + "\\s+", std::regex::icase))) return "";
  size_t start = sm.position(0) + sm[0].length();
  size_t end = afterEngine.size();

  std::string tail = afterEngine.substr(start);
  for (const auto& stop : stopKeywords) {
    std::smatch stm;
    if (std::regex_search(tail, stm, std::regex("\\b" + stop + "\\b", std::regex::icase))) {
      size_t cand = start + stm.position(0);
      if (cand < end) end = cand;
    }
  }
  return trim(afterEngine.substr(start, end - start));
}
}  // namespace

std::map<std::string, ParsedTable> parseDdlForDatabase(const std::string& content, const std::string& targetDb) {
  auto statements = splitSqlStatements(content);
  std::map<std::string, ParsedTable> allDefs;
  std::map<std::string, std::string> clones;

  for (const auto& stmt : statements) {
    if (std::regex_search(stmt, std::regex(R"(^\s*CREATE\s+DATABASE\b)", std::regex::icase))) continue;
    if (std::regex_search(stmt, std::regex(R"(^\s*CREATE\s+MATERIALIZED\s+VIEW\b)", std::regex::icase))) continue;

    std::smatch cloneM;
    if (std::regex_search(stmt, cloneM,
                          std::regex(R"(CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\.(\w+)\s+AS\s+(\w+)\.(\w+))",
                                     std::regex::icase))) {
      clones[cloneM[1].str() + "." + cloneM[2].str()] = cloneM[3].str() + "." + cloneM[4].str();
      continue;
    }

    std::smatch createM;
    if (std::regex_search(stmt, createM,
                          std::regex(R"(CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\.(\w+)\s*\()",
                                     std::regex::icase))) {
      std::string fullKey = createM[1].str() + "." + createM[2].str();
      ParsedTable t;
      t.columns = parseCreateTableColumns(stmt);
      t.engineFull = extractEngineFullFromDdl(stmt);
      t.partitionKey = extractClauseBetween(stmt, "PARTITION BY", {"ORDER BY", "PRIMARY KEY", "TTL", "SETTINGS"});
      t.sortingKey = extractClauseBetween(stmt, "ORDER BY", {"TTL", "SETTINGS", "SAMPLE BY"});
      t.ttl = extractClauseBetween(stmt, "TTL", {"SETTINGS"});
      allDefs[fullKey] = t;
      continue;
    }

    std::smatch alterM;
    if (std::regex_search(stmt, alterM,
                          std::regex(R"(ALTER\s+TABLE\s+(\w+)\.(\w+)\s+ADD\s+COLUMN\s+(?:IF\s+NOT\s+EXISTS\s+)?)",
                                     std::regex::icase))) {
      std::string fullKey = alterM[1].str() + "." + alterM[2].str();
      std::string rest = stmt.substr(alterM.position(0) + alterM[0].length());
      ParsedColumn col;
      if (parseColumnDef(rest, col)) {
        auto it = allDefs.find(fullKey);
        if (it != allDefs.end()) {
          bool exists = false;
          for (const auto& c : it->second.columns)
            if (c.name == col.name) { exists = true; break; }
          if (!exists) it->second.columns.push_back(col);
        }
      }
    }
  }

  std::map<std::string, ParsedTable> result;
  for (const auto& [fullKey, def] : allDefs) {
    auto dot = fullKey.find('.');
    if (fullKey.substr(0, dot) == targetDb) result[fullKey.substr(dot + 1)] = def;
  }

  for (const auto& [fullKey, sourceKey] : clones) {
    auto dot = fullKey.find('.');
    if (fullKey.substr(0, dot) != targetDb) continue;
    auto src = allDefs.find(sourceKey);
    if (src != allDefs.end()) result[fullKey.substr(dot + 1)] = src->second;
  }

  // 二次扫描：clone 出来的表也吸收其后的 ALTER ADD COLUMN
  for (const auto& stmt : statements) {
    std::smatch alterM;
    if (!std::regex_search(stmt, alterM,
                           std::regex(R"(ALTER\s+TABLE\s+(\w+)\.(\w+)\s+ADD\s+COLUMN\s+(?:IF\s+NOT\s+EXISTS\s+)?)",
                                      std::regex::icase)))
      continue;
    if (alterM[1].str() != targetDb) continue;
    auto it = result.find(alterM[2].str());
    if (it == result.end()) continue;
    std::string rest = stmt.substr(alterM.position(0) + alterM[0].length());
    ParsedColumn col;
    if (parseColumnDef(rest, col)) {
      bool exists = false;
      for (const auto& c : it->second.columns)
        if (c.name == col.name) { exists = true; break; }
      if (!exists) it->second.columns.push_back(col);
    }
  }

  return result;
}

std::vector<ParsedMaterializedView> parseDdlMaterializedViews(const std::string& content, const std::string& targetDb) {
  auto statements = splitSqlStatements(content);
  std::vector<ParsedMaterializedView> result;
  for (const auto& stmt : statements) {
    std::smatch m;
    if (!std::regex_search(
            stmt, m,
            std::regex(
                R"(CREATE\s+MATERIALIZED\s+VIEW\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\.(\w+)\s+TO\s+(?:\w+\.)?(\w+)\s+AS\s+(SELECT\b[\s\S]+))",
                std::regex::icase)))
      continue;
    if (m[1].str() != targetDb) continue;
    result.push_back({m[2].str(), m[3].str(), m[4].str()});
  }
  return result;
}

// ===== normalize 助手 =====
std::string normalizeKey(const std::string& key) {
  std::string s = trim(key);
  if (s.size() >= 2 && s.front() == '(' && s.back() == ')') s = s.substr(1, s.size() - 2);
  return trim(collapseSpaces(s));
}

std::string normalizeType(const std::string& type) {
  std::smatch m;
  if (std::regex_match(type, m, std::regex(R"(^Decimal(\d+)\((\d+)\)$)"))) {
    int bits = std::stoi(m[1]);
    int precision = bits == 32 ? 9 : bits == 64 ? 18 : bits == 128 ? 38 : bits == 256 ? 76 : 0;
    if (precision) return "Decimal(" + std::to_string(precision) + ", " + m[2].str() + ")";
  }
  std::smatch nm;
  if (std::regex_match(type, nm, std::regex(R"(^(Nullable|LowCardinality|Array)\((.+)\)$)")))
    return nm[1].str() + "(" + normalizeType(nm[2].str()) + ")";
  return type;
}

std::string normalizeDefault(const std::string& def) { return toLower(trim(collapseSpaces(def))); }

std::string extractEnginePart(const std::string& engineFull) {
  std::smatch m;
  if (std::regex_search(engineFull, m, std::regex(R"(^(\w+(?:\([^)]*\))?))"))) return m[1];
  return engineFull;
}

std::string normalizeEngine(const std::string& engine) {
  std::string s;
  for (char c : engine)
    if (c != ' ' && c != '\t' && c != '\r' && c != '\n') s += c;  // 去全部空白
  // 去尾部空括号 ()
  if (s.size() >= 2 && s.substr(s.size() - 2) == "()") s = s.substr(0, s.size() - 2);
  return s;
}

std::string normalizeTtl(const std::string& ttl) {
  std::string s = toLower(trim(collapseSpaces(ttl)));
  s = std::regex_replace(
      s, std::regex(R"(interval\s+(\d+)\s+(second|minute|hour|day|week|month|quarter|year))"), "tointerval$2($1)");
  s = std::regex_replace(s, std::regex(R"(\s+delete\s*$)"), "");
  return s;
}

std::string extractTtlFromCreateQuery(const std::string& sql) {
  std::smatch m;
  if (std::regex_search(sql, m, std::regex(R"(\bTTL\s+([\s\S]+?)(?:\s+SETTINGS\b|$))", std::regex::icase)))
    return trim(m[1]);
  return "";
}

std::string extractMvToTable(const std::string& sql) {
  std::smatch m;
  if (std::regex_search(sql, m, std::regex(R"(\bTO\s+(?:\w+\.)?(\w+))", std::regex::icase))) return m[1];
  return "";
}

std::string extractMvSelect(const std::string& sql) {
  std::smatch m;
  if (std::regex_search(sql, m, std::regex(R"(\bAS\s+(SELECT\b[\s\S]+))", std::regex::icase))) return m[1];
  return "";
}

std::string normalizeMvSelect(const std::string& select) {
  std::string s = select;
  s = std::regex_replace(s, std::regex("`"), "");
  s = std::regex_replace(s, std::regex(R"(\b\w+\.)"), "");
  s = collapseSpaces(s);
  s = std::regex_replace(s, std::regex(R"(\s*,\s*)"), ", ");
  s = std::regex_replace(s, std::regex(R"(\(\s+)"), "(");
  s = std::regex_replace(s, std::regex(R"(\s+\))"), ")");
  return toLower(trim(s));
}

}  // namespace ChDdl
