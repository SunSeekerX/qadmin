using System.Text;
using System.Text.RegularExpressions;

namespace QAdmin.Modules.Monitor;

// ClickHouse DDL/SQL 解析工具，逐字移植 NestJS mon_clickhouse.service.ts 末尾的解析函数。
// 纯函数（输入字符串 → 输出结构），不碰 IO。
public static class ChDdlParser
{
    public sealed class ParsedTable
    {
        public List<ParsedColumn> Columns { get; set; } = new();
        public string EngineFull { get; set; } = "";
        public string PartitionKey { get; set; } = "";
        public string SortingKey { get; set; } = "";
        public string Ttl { get; set; } = "";
    }

    public sealed class ParsedMaterializedView
    {
        public string Name { get; set; } = "";
        public string ToTable { get; set; } = "";
        public string SelectBody { get; set; } = "";
    }

    // ========== 语句切分 ==========

    public static List<string> SplitSqlStatements(string sql)
    {
        var statements = new List<string>();
        var current = new StringBuilder();
        bool inSingleQuote = false, inDoubleQuote = false, inBacktick = false, inLineComment = false, inBlockComment = false;

        for (var i = 0; i < sql.Length; i++)
        {
            var ch = sql[i];
            var next = i + 1 < sql.Length ? sql[i + 1] : '\0';

            if (inLineComment) { if (ch == '\n') inLineComment = false; continue; }
            if (inBlockComment) { if (ch == '*' && next == '/') { i++; inBlockComment = false; } continue; }
            if (inSingleQuote)
            {
                current.Append(ch);
                if (ch == '\\') { current.Append(next); i++; }
                else if (ch == '\'' && next == '\'') { current.Append('\''); i++; }
                else if (ch == '\'') inSingleQuote = false;
                continue;
            }
            if (inDoubleQuote) { current.Append(ch); if (ch == '"') inDoubleQuote = false; continue; }
            if (inBacktick) { current.Append(ch); if (ch == '`') inBacktick = false; continue; }

            if (ch == '-' && next == '-') { inLineComment = true; i++; continue; }
            if (ch == '/' && next == '*') { inBlockComment = true; i++; continue; }
            if (ch == '\'') { inSingleQuote = true; current.Append(ch); continue; }
            if (ch == '"') { inDoubleQuote = true; current.Append(ch); continue; }
            if (ch == '`') { inBacktick = true; current.Append(ch); continue; }

            if (ch == ';')
            {
                var trimmed = current.ToString().Trim();
                if (trimmed.Length > 0) statements.Add(trimmed);
                current.Clear();
                continue;
            }
            current.Append(ch);
        }

        var last = current.ToString().Trim();
        if (last.Length > 0) statements.Add(last);
        return statements;
    }

    public static string? ExtractTargetDatabase(string sql)
    {
        var createTable = Regex.Match(sql, @"CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\.", RegexOptions.IgnoreCase);
        if (createTable.Success) return createTable.Groups[1].Value;
        var alterTable = Regex.Match(sql, @"ALTER\s+TABLE\s+(\w+)\.", RegexOptions.IgnoreCase);
        if (alterTable.Success) return alterTable.Groups[1].Value;
        var createMv = Regex.Match(sql, @"CREATE\s+MATERIALIZED\s+VIEW\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\.", RegexOptions.IgnoreCase);
        if (createMv.Success) return createMv.Groups[1].Value;
        return null;
    }

    // ========== DDL 文件解析 ==========

    public static Dictionary<string, ParsedTable> ParseDdlForDatabase(string content, string targetDb)
    {
        var statements = SplitSqlStatements(content);
        var allDefs = new Dictionary<string, ParsedTable>();
        var clones = new Dictionary<string, string>();

        foreach (var stmt in statements)
        {
            if (Regex.IsMatch(stmt, @"^\s*CREATE\s+DATABASE\b", RegexOptions.IgnoreCase)) continue;
            if (Regex.IsMatch(stmt, @"^\s*CREATE\s+MATERIALIZED\s+VIEW\b", RegexOptions.IgnoreCase)) continue;

            var cloneMatch = Regex.Match(stmt, @"CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\.(\w+)\s+AS\s+(\w+)\.(\w+)", RegexOptions.IgnoreCase);
            if (cloneMatch.Success)
            {
                clones[$"{cloneMatch.Groups[1].Value}.{cloneMatch.Groups[2].Value}"] = $"{cloneMatch.Groups[3].Value}.{cloneMatch.Groups[4].Value}";
                continue;
            }

            var createMatch = Regex.Match(stmt, @"CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\.(\w+)\s*\(", RegexOptions.IgnoreCase);
            if (createMatch.Success)
            {
                var fullKey = $"{createMatch.Groups[1].Value}.{createMatch.Groups[2].Value}";
                allDefs[fullKey] = new ParsedTable
                {
                    Columns = ParseCreateTableColumns(stmt),
                    EngineFull = ExtractEngineFullFromDdl(stmt),
                    PartitionKey = ExtractClauseBetween(stmt, "PARTITION BY", new[] { "ORDER BY", "PRIMARY KEY", "TTL", "SETTINGS" }),
                    SortingKey = ExtractClauseBetween(stmt, "ORDER BY", new[] { "TTL", "SETTINGS", "SAMPLE BY" }),
                    Ttl = ExtractClauseBetween(stmt, "TTL", new[] { "SETTINGS" }),
                };
                continue;
            }

            var alterMatch = Regex.Match(stmt, @"ALTER\s+TABLE\s+(\w+)\.(\w+)\s+ADD\s+COLUMN\s+(?:IF\s+NOT\s+EXISTS\s+)?", RegexOptions.IgnoreCase);
            if (alterMatch.Success)
            {
                var fullKey = $"{alterMatch.Groups[1].Value}.{alterMatch.Groups[2].Value}";
                var rest = stmt.Substring(alterMatch.Index + alterMatch.Length);
                var col = ParseColumnDef(rest);
                if (col != null && allDefs.TryGetValue(fullKey, out var existing) && !existing.Columns.Any(c => c.Name == col.Name))
                    existing.Columns.Add(col);
            }
        }

        var result = new Dictionary<string, ParsedTable>();
        foreach (var (fullKey, def) in allDefs)
        {
            var parts = fullKey.Split('.');
            if (parts[0] == targetDb) result[parts[1]] = def;
        }

        foreach (var (fullKey, sourceKey) in clones)
        {
            var parts = fullKey.Split('.');
            if (parts[0] != targetDb) continue;
            if (allDefs.TryGetValue(sourceKey, out var source))
                result[parts[1]] = new ParsedTable
                {
                    Columns = new List<ParsedColumn>(source.Columns),
                    EngineFull = source.EngineFull,
                    PartitionKey = source.PartitionKey,
                    SortingKey = source.SortingKey,
                    Ttl = source.Ttl,
                };
        }

        foreach (var stmt in statements)
        {
            var alterMatch = Regex.Match(stmt, @"ALTER\s+TABLE\s+(\w+)\.(\w+)\s+ADD\s+COLUMN\s+(?:IF\s+NOT\s+EXISTS\s+)?", RegexOptions.IgnoreCase);
            if (!alterMatch.Success) continue;
            var db = alterMatch.Groups[1].Value;
            var table = alterMatch.Groups[2].Value;
            if (db != targetDb) continue;
            if (!result.TryGetValue(table, out var existing)) continue;
            var rest = stmt.Substring(alterMatch.Index + alterMatch.Length);
            var col = ParseColumnDef(rest);
            if (col != null && !existing.Columns.Any(c => c.Name == col.Name)) existing.Columns.Add(col);
        }

        return result;
    }

    private static string StripLineComments(string sql)
    {
        var result = new StringBuilder();
        var inQuote = false;
        var i = 0;
        while (i < sql.Length)
        {
            var ch = sql[i];
            if (inQuote)
            {
                result.Append(ch);
                if (ch == '\'' && i + 1 < sql.Length && sql[i + 1] == '\'') { result.Append('\''); i += 2; continue; }
                if (ch == '\'') inQuote = false;
                i++;
                continue;
            }
            if (ch == '\'') { inQuote = true; result.Append(ch); i++; continue; }
            if (ch == '-' && i + 1 < sql.Length && sql[i + 1] == '-')
            {
                var nl = sql.IndexOf('\n', i);
                i = nl == -1 ? sql.Length : nl;
                continue;
            }
            result.Append(ch);
            i++;
        }
        return result.ToString();
    }

    private static List<ParsedColumn> ParseCreateTableColumns(string sql)
    {
        var bodyStart = sql.IndexOf('(');
        if (bodyStart == -1) return new List<ParsedColumn>();

        var depth = 1;
        var i = bodyStart + 1;
        while (i < sql.Length && depth > 0)
        {
            var ch = sql[i];
            if (ch == '\'') { i++; while (i < sql.Length && sql[i] != '\'') i++; i++; continue; }
            if (ch == '(') depth++;
            if (ch == ')') depth--;
            i++;
        }
        var rawBody = sql.Substring(bodyStart + 1, (i - 1) - (bodyStart + 1));
        var body = StripLineComments(rawBody);

        var parts = new List<string>();
        var current = new StringBuilder();
        depth = 0;
        foreach (var ch in body)
        {
            if (ch == '(') depth++;
            if (ch == ')') depth--;
            if (ch == ',' && depth == 0) { parts.Add(current.ToString().Trim()); current.Clear(); }
            else current.Append(ch);
        }
        if (current.ToString().Trim().Length > 0) parts.Add(current.ToString().Trim());

        return parts.Select(ParseColumnDef).Where(c => c != null).Select(c => c!).ToList();
    }

    private static ParsedColumn? ParseColumnDef(string line)
    {
        var trimmed = line.Trim();
        if (trimmed.Length == 0) return null;

        var nameMatch = Regex.Match(trimmed, @"^`?(\w+)`?\s+");
        if (!nameMatch.Success) return null;
        var name = nameMatch.Groups[1].Value;
        var pos = nameMatch.Length;

        var type = new StringBuilder();
        var depth = 0;
        while (pos < trimmed.Length)
        {
            var ch = trimmed[pos];
            if (ch == '(') depth++;
            if (ch == ')') depth--;
            if (ch == ' ' && depth == 0) break;
            type.Append(ch);
            pos++;
        }
        if (type.Length == 0) return null;

        var defaultKind = "";
        var defaultExpression = "";
        var rest = trimmed.Substring(pos).Trim();
        var defMatch = Regex.Match(rest, @"^(DEFAULT|MATERIALIZED|ALIAS)\s+", RegexOptions.IgnoreCase);
        if (defMatch.Success)
        {
            defaultKind = defMatch.Groups[1].Value.ToUpperInvariant();
            var expr = rest.Substring(defMatch.Length);
            expr = Regex.Replace(expr, @"\s+AFTER\s+\S+\s*$", "", RegexOptions.IgnoreCase);
            expr = Regex.Replace(expr, @"\s+COMMENT\s+'(?:[^'\\]|\\.)*'\s*$", "", RegexOptions.IgnoreCase);
            defaultExpression = expr.Trim();
        }

        return new ParsedColumn { Name = name, Type = type.ToString(), DefaultKind = defaultKind, DefaultExpression = defaultExpression };
    }

    private static string ExtractEngineFullFromDdl(string sql)
    {
        var match = Regex.Match(sql, @"\)\s*ENGINE\s*=\s*(\w+(?:\([^)]*\))?)", RegexOptions.IgnoreCase);
        return match.Success ? match.Groups[1].Value : "";
    }

    private static string ExtractClauseBetween(string sql, string startKeyword, string[] stopKeywords)
    {
        var enginePos = Regex.Match(sql, @"\)\s*ENGINE\b", RegexOptions.IgnoreCase);
        if (!enginePos.Success) return "";
        var afterEngine = sql.Substring(enginePos.Index);

        var startMatch = Regex.Match(afterEngine, $@"\b{startKeyword}\s+", RegexOptions.IgnoreCase);
        if (!startMatch.Success) return "";

        var start = startMatch.Index + startMatch.Length;
        var end = afterEngine.Length;

        foreach (var stop in stopKeywords)
        {
            var stopMatch = Regex.Match(afterEngine.Substring(start), $@"\b{stop}\b", RegexOptions.IgnoreCase);
            if (stopMatch.Success && start + stopMatch.Index < end) end = start + stopMatch.Index;
        }

        return afterEngine.Substring(start, end - start).Trim();
    }

    // ========== 归一化 ==========

    public static string NormalizeKey(string key)
    {
        var s = key.Trim();
        if (s.StartsWith("(") && s.EndsWith(")")) s = s.Substring(1, s.Length - 2);
        return Regex.Replace(s, @"\s+", " ").Trim();
    }

    private static readonly Dictionary<int, int> DecimalPrecision = new() { [32] = 9, [64] = 18, [128] = 38, [256] = 76 };

    public static string NormalizeType(string type)
    {
        var m = Regex.Match(type, @"^Decimal(\d+)\((\d+)\)$");
        if (m.Success && DecimalPrecision.TryGetValue(int.Parse(m.Groups[1].Value), out var precision))
            return $"Decimal({precision}, {m.Groups[2].Value})";
        var nm = Regex.Match(type, @"^(Nullable|LowCardinality|Array)\((.+)\)$");
        if (nm.Success) return $"{nm.Groups[1].Value}({NormalizeType(nm.Groups[2].Value)})";
        return type;
    }

    public static string NormalizeDefault(string def) => Regex.Replace(def, @"\s+", " ").Trim().ToLowerInvariant();

    public static string ExtractEnginePart(string engineFull)
    {
        var match = Regex.Match(engineFull, @"^(\w+(?:\([^)]*\))?)");
        return match.Success ? match.Groups[1].Value : engineFull;
    }

    public static string NormalizeEngine(string engine) => Regex.Replace(Regex.Replace(engine, @"\s+", ""), @"\(\)$", "");

    public static string NormalizeTtl(string ttl)
    {
        var s = Regex.Replace(ttl, @"\s+", " ").Trim().ToLowerInvariant();
        s = Regex.Replace(s, @"interval\s+(\d+)\s+(second|minute|hour|day|week|month|quarter|year)",
            m => $"tointerval{m.Groups[2].Value}({m.Groups[1].Value})");
        s = Regex.Replace(s, @"\s+delete\s*$", "");
        return s;
    }

    public static string ExtractTtlFromCreateQuery(string sql)
    {
        var match = Regex.Match(sql, @"\bTTL\s+(.+?)(?:\s+SETTINGS\b|\s*$)", RegexOptions.IgnoreCase | RegexOptions.Singleline);
        return match.Success ? match.Groups[1].Value.Trim() : "";
    }

    public static string ExtractMvToTable(string sql)
    {
        var match = Regex.Match(sql, @"\bTO\s+(?:\w+\.)?(\w+)", RegexOptions.IgnoreCase);
        return match.Success ? match.Groups[1].Value : "";
    }

    public static string ExtractMvSelect(string sql)
    {
        var match = Regex.Match(sql, @"\bAS\s+(SELECT\b.+)", RegexOptions.IgnoreCase | RegexOptions.Singleline);
        return match.Success ? match.Groups[1].Value : "";
    }

    public static string NormalizeMvSelect(string select)
    {
        var s = select.Replace("`", "");
        s = Regex.Replace(s, @"\b\w+\.", "");
        s = Regex.Replace(s, @"\s+", " ");
        s = Regex.Replace(s, @"\s*,\s*", ", ");
        s = Regex.Replace(s, @"\(\s+", "(");
        s = Regex.Replace(s, @"\s+\)", ")");
        return s.Trim().ToLowerInvariant();
    }

    public static List<ParsedMaterializedView> ParseDdlMaterializedViews(string content, string targetDb)
    {
        var statements = SplitSqlStatements(content);
        var result = new List<ParsedMaterializedView>();
        foreach (var stmt in statements)
        {
            var match = Regex.Match(stmt, @"CREATE\s+MATERIALIZED\s+VIEW\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+)\.(\w+)\s+TO\s+(?:\w+\.)?(\w+)\s+AS\s+(SELECT\b.+)", RegexOptions.IgnoreCase | RegexOptions.Singleline);
            if (!match.Success) continue;
            if (match.Groups[1].Value != targetDb) continue;
            result.Add(new ParsedMaterializedView { Name = match.Groups[2].Value, ToTable = match.Groups[3].Value, SelectBody = match.Groups[4].Value });
        }
        return result;
    }
}
