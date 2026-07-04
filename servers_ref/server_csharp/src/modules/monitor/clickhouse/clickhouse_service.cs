using System.Text.Json.Nodes;
using QAdmin.Common;
using QAdmin.Config;
using QAdmin.Infrastructure.ClickHouse;

namespace QAdmin.Modules.Monitor;

// ClickHouse 管理（监控子域）。权威：NestJS modules/monitor/mon_clickhouse.service.ts。
// 走共享 ClickHouseClient（HTTP），CH 不可用时 client 抛 ClickHouseUnavailableException → filter 映射 503。
// getOverview 例外：dashboard 聚合用，CH 异常吞掉返回 connected:false（对齐 NestJS）。
public sealed class ClickHouseService
{
    private const int Limit = 500;

    private readonly ClickHouseClient _ch;
    private readonly AppConfig _cfg;
    private readonly ILogger<ClickHouseService> _logger;

    public ClickHouseService(ClickHouseClient ch, AppConfig cfg, ILogger<ClickHouseService> logger)
    {
        _ch = ch;
        _cfg = cfg;
        _logger = logger;
    }

    private string Db => _cfg.ClickHouse.Database;

    // ========== JSON 取值小工具 ==========

    private static string Str(JsonObject row, string key)
        => row.TryGetPropertyValue(key, out var v) && v != null ? v.ToString() : "";

    private static long Num(JsonObject row, string key)
        => long.TryParse(Str(row, key), out var n) ? n : 0;

    // ========== 验证 ==========

    private async Task<string> ValidateTableNameAsync(string tableName)
    {
        var rows = await _ch.QueryAsync(
            "SELECT name FROM system.tables WHERE database = currentDatabase() AND name = {name:String}",
            new Dictionary<string, object?> { ["name"] = tableName });
        if (rows.Count == 0) throw new ApiException("表不存在");
        return Str(rows[0], "name");
    }

    private async Task<string> ValidateColumnNameAsync(string tableName, string columnName)
    {
        var rows = await _ch.QueryAsync(
            "SELECT name FROM system.columns WHERE database = currentDatabase() AND table = {t:String} AND name = {n:String}",
            new Dictionary<string, object?> { ["t"] = tableName, ["n"] = columnName });
        if (rows.Count == 0) throw new ApiException("列不存在");
        return Str(rows[0], "name");
    }

    // ========== 表概览 ==========

    public async Task<List<object>> GetTablesAsync()
    {
        var tablesTask = _ch.QueryAsync(@"
            SELECT name AS tableName, engine, total_rows AS totalRows, total_bytes AS totalBytes,
                   partition_key AS partitionKey, sorting_key AS sortingKey, primary_key AS primaryKey,
                   metadata_modification_time AS metadataModificationTime
            FROM system.tables
            WHERE database = currentDatabase() AND engine NOT IN ('MaterializedView', 'View')
            ORDER BY name");
        var partsTask = _ch.QueryAsync(@"
            SELECT table AS tableName, count() AS partitionCount, sum(rows) AS activeRows,
                   sum(bytes_on_disk) AS diskBytes, min(min_date) AS minDate, max(max_date) AS maxDate
            FROM system.parts
            WHERE database = currentDatabase() AND active = 1
            GROUP BY table ORDER BY table");
        await Task.WhenAll(tablesTask, partsTask);
        var tables = tablesTask.Result;
        var parts = partsTask.Result;

        var partsMap = parts.ToDictionary(p => Str(p, "tableName"));
        var result = new List<object>(tables.Count);
        foreach (var t in tables)
        {
            var name = Str(t, "tableName");
            partsMap.TryGetValue(name, out var p);
            result.Add(new
            {
                tableName = name,
                engine = Str(t, "engine"),
                totalRows = Num(t, "totalRows"),
                totalBytes = Num(t, "totalBytes"),
                partitionKey = Str(t, "partitionKey"),
                sortingKey = Str(t, "sortingKey"),
                primaryKey = Str(t, "primaryKey"),
                metadataModificationTime = Str(t, "metadataModificationTime"),
                partitionCount = p != null ? Num(p, "partitionCount") : 0,
                activeRows = p != null ? Num(p, "activeRows") : 0,
                diskBytes = p != null ? Num(p, "diskBytes") : 0,
                minDate = p != null ? Str(p, "minDate") : "",
                maxDate = p != null ? Str(p, "maxDate") : "",
            });
        }
        return result;
    }

    // ========== Dashboard 概览（CH 异常吞掉返回 connected:false） ==========

    public async Task<object> GetOverviewAsync()
    {
        try
        {
            var metaTask = _ch.QueryAsync("SELECT version() AS version, toString(uptime()) AS uptime, currentDatabase() AS db");
            var partsTask = _ch.QueryAsync(@"
                SELECT table AS tableName, sum(rows) AS rows, sum(bytes_on_disk) AS bytes
                FROM system.parts WHERE database = currentDatabase() AND active = 1
                GROUP BY table ORDER BY bytes DESC");
            await Task.WhenAll(metaTask, partsTask);
            var meta = metaTask.Result;
            var parts = partsTask.Result;

            long totalRows = parts.Sum(p => Num(p, "rows"));
            long totalBytes = parts.Sum(p => Num(p, "bytes"));
            long uptimeSeconds = meta.Count > 0 ? Num(meta[0], "uptime") : 0;
            var days = uptimeSeconds / 86400;
            var hours = (uptimeSeconds % 86400) / 3600;
            var minutes = (uptimeSeconds % 3600) / 60;
            return new
            {
                connected = true,
                version = meta.Count > 0 ? Str(meta[0], "version") : "",
                database = meta.Count > 0 ? Str(meta[0], "db") : "",
                uptime = $"{days}天{hours}小时{minutes}分钟",
                tableCount = parts.Count,
                totalRows,
                totalBytes,
                topTables = parts.Take(5).Select(p => new { tableName = Str(p, "tableName"), rows = Num(p, "rows"), bytes = Num(p, "bytes") }).ToArray(),
            };
        }
        catch (Exception e)
        {
            _logger.LogWarning(e, "ClickHouse 概览获取失败");
            return new { connected = false, version = "", database = "", uptime = "", tableCount = 0, totalRows = 0, totalBytes = 0, topTables = Array.Empty<object>() };
        }
    }

    // ========== 列信息 ==========

    public async Task<List<JsonObject>> GetColumnsAsync(string tableName)
    {
        var safe = await ValidateTableNameAsync(tableName);
        return await _ch.QueryAsync(@"
            SELECT name AS columnName, type AS columnType, default_kind AS defaultKind,
                   default_expression AS defaultExpression, comment,
                   is_in_sorting_key AS isInSortingKey, is_in_primary_key AS isInPrimaryKey,
                   is_in_partition_key AS isInPartitionKey
            FROM system.columns WHERE database = currentDatabase() AND table = {t:String}
            ORDER BY position",
            new Dictionary<string, object?> { ["t"] = safe });
    }

    // ========== 数据浏览 ==========

    public async Task<object> GetTableDataAsync(string tableName, ChTableDataQuery dto)
    {
        var safe = await ValidateTableNameAsync(tableName);

        var infoRows = await _ch.QueryAsync(
            "SELECT sorting_key AS sortingKey FROM system.tables WHERE database = currentDatabase() AND name = {t:String}",
            new Dictionary<string, object?> { ["t"] = safe });
        var sortingKey = infoRows.Count > 0 ? Str(infoRows[0], "sortingKey") : "";

        var whereClause = "";
        var parameters = new Dictionary<string, object?>();
        if (!string.IsNullOrEmpty(dto.FilterColumn) && !string.IsNullOrEmpty(dto.FilterValue))
        {
            var safeCol = await ValidateColumnNameAsync(safe, dto.FilterColumn);
            if (dto.FilterMode == "exact")
            {
                whereClause = $"WHERE `{safeCol}` = {{filterVal:String}}";
                parameters["filterVal"] = dto.FilterValue;
            }
            else
            {
                whereClause = $"WHERE toString(`{safeCol}`) LIKE {{filterVal:String}}";
                parameters["filterVal"] = $"%{dto.FilterValue}%";
            }
        }

        var orderClause = "";
        if (!string.IsNullOrEmpty(dto.OrderByColumn))
        {
            var safeOrderCol = await ValidateColumnNameAsync(safe, dto.OrderByColumn);
            var direction = dto.IsAsc == "ascending" ? "ASC" : "DESC";
            orderClause = $"ORDER BY `{safeOrderCol}` {direction}";
        }
        else if (!string.IsNullOrEmpty(sortingKey))
        {
            orderClause = $"ORDER BY {sortingKey}";
        }

        var take = dto.Take;
        var skip = dto.Skip;

        var countParams = new Dictionary<string, object?>(parameters);
        var dataParams = new Dictionary<string, object?>(parameters) { ["lim"] = take, ["off"] = skip };
        var countTask = _ch.QueryAsync($"SELECT count() AS total FROM `{safe}` {whereClause}", countParams);
        var rowsTask = _ch.QueryAsync($"SELECT * FROM `{safe}` {whereClause} {orderClause} LIMIT {{lim:UInt32}} OFFSET {{off:UInt32}}", dataParams);
        await Task.WhenAll(countTask, rowsTask);
        var countRows = countTask.Result;
        var rows = rowsTask.Result;

        var total = countRows.Count > 0 ? Num(countRows[0], "total") : 0;

        List<string> columns;
        if (rows.Count > 0)
        {
            columns = rows[0].Select(kv => kv.Key).ToList();
        }
        else
        {
            var colResult = await _ch.QueryAsync(
                "SELECT name AS columnName FROM system.columns WHERE database = currentDatabase() AND table = {t:String} ORDER BY position",
                new Dictionary<string, object?> { ["t"] = safe });
            columns = colResult.Select(c => Str(c, "columnName")).ToList();
        }

        return new { rows, total, columns };
    }

    // ========== 建表语句 ==========

    public async Task<object> GetCreateSqlAsync(string tableName)
    {
        var safe = await ValidateTableNameAsync(tableName);
        var rows = await _ch.QueryAsync($"SHOW CREATE TABLE `{safe}`");
        return new { tableName = safe, createSql = rows.Count > 0 ? Str(rows[0], "statement") : "" };
    }

    // ========== DDL 文件 ==========

    private string ReadDdlFile()
    {
        var dir = !string.IsNullOrEmpty(_cfg.ClickHouse.DdlDir)
            ? _cfg.ClickHouse.DdlDir
            // 下沉一层后 cwd-相对引用比根级后端多一层 ../（servers_ref/server_csharp）
            : Path.GetFullPath(Path.Combine(Directory.GetCurrentDirectory(), "..", "..", "server_data", "shared", "clickhouse"));
        var ddlPath = Path.Combine(dir, "clickhouse_ddl.sql");
        try
        {
            var raw = File.ReadAllText(ddlPath);
            // DDL 用 __DB__ 占位模板，按当前库名替换
            return raw.Replace("__DB__", Db);
        }
        catch (Exception e)
        {
            _logger.LogError(e, "读取 clickhouse_ddl.sql 失败");
            throw new ApiException("clickhouse_ddl.sql 文件不存在");
        }
    }

    public object GetDdlContent() => new { content = ReadDdlFile(), database = Db };

    // ========== Schema 快照 ==========

    public async Task<object> GetSchemaSnapshotAsync()
    {
        var tablesTask = _ch.QueryAsync(@"
            SELECT name AS tableName, engine, engine_full AS engineFull, partition_key AS partitionKey,
                   sorting_key AS sortingKey, primary_key AS primaryKey, sampling_key AS samplingKey,
                   create_table_query AS createTableQuery
            FROM system.tables
            WHERE database = currentDatabase() AND engine NOT IN ('MaterializedView', 'View')
            ORDER BY name");
        var columnsTask = _ch.QueryAsync(@"
            SELECT table AS tableName, name, type, default_kind AS defaultKind, default_expression AS defaultExpression
            FROM system.columns WHERE database = currentDatabase() ORDER BY table, position");
        await Task.WhenAll(tablesTask, columnsTask);
        var tables = tablesTask.Result;
        var allColumns = columnsTask.Result;

        var columnsByTable = new Dictionary<string, List<object>>();
        foreach (var col in allColumns)
        {
            var t = Str(col, "tableName");
            if (!columnsByTable.TryGetValue(t, out var arr)) { arr = new(); columnsByTable[t] = arr; }
            arr.Add(new { name = Str(col, "name"), type = Str(col, "type"), defaultKind = Str(col, "defaultKind"), defaultExpression = Str(col, "defaultExpression") });
        }

        var tableList = tables.Select(t =>
        {
            var createQuery = Str(t, "createTableQuery");
            var ttlMatch = global::System.Text.RegularExpressions.Regex.Match(createQuery, @"TTL\s+(.+?)(?:\s+SETTINGS|\s*$)", global::System.Text.RegularExpressions.RegexOptions.IgnoreCase | global::System.Text.RegularExpressions.RegexOptions.Singleline);
            var name = Str(t, "tableName");
            return new
            {
                tableName = name,
                engine = Str(t, "engine"),
                engineFull = Str(t, "engineFull"),
                partitionKey = Str(t, "partitionKey"),
                sortingKey = Str(t, "sortingKey"),
                primaryKey = Str(t, "primaryKey"),
                samplingKey = Str(t, "samplingKey"),
                ttlExpression = ttlMatch.Success ? ttlMatch.Groups[1].Value.Trim() : "",
                columns = columnsByTable.TryGetValue(name, out var c) ? c : new List<object>(),
                createTableSql = createQuery,
            };
        }).ToList();

        return new { database = Db, tables = tableList };
    }

    // ========== Schema Diff ==========

    public async Task<SchemaDiffResult> GetSchemaDiffAsync()
    {
        var content = ReadDdlFile();
        var currentDb = Db;

        var expectedTables = ChDdlParser.ParseDdlForDatabase(content, currentDb);
        var expectedMvs = ChDdlParser.ParseDdlMaterializedViews(content, currentDb);

        var actualTablesTask = _ch.QueryAsync(@"
            SELECT name, engine, engine_full AS engineFull, partition_key AS partitionKey,
                   sorting_key AS sortingKey, create_table_query AS createTableQuery
            FROM system.tables WHERE database = currentDatabase() AND engine NOT IN ('MaterializedView', 'View')");
        var actualColumnsTask = _ch.QueryAsync(@"
            SELECT table, name, type, default_kind AS defaultKind, default_expression AS defaultExpression
            FROM system.columns WHERE database = currentDatabase() ORDER BY table, position");
        var actualMvsTask = _ch.QueryAsync(@"
            SELECT name, create_table_query AS createTableQuery
            FROM system.tables WHERE database = currentDatabase() AND engine = 'MaterializedView'");
        await Task.WhenAll(actualTablesTask, actualColumnsTask, actualMvsTask);
        var actualTables = actualTablesTask.Result;
        var actualColumns = actualColumnsTask.Result;
        var actualMvs = actualMvsTask.Result;

        var actualTableMap = actualTables.ToDictionary(t => Str(t, "name"));
        var actualColMap = new Dictionary<string, List<ParsedColumn>>();
        foreach (var col in actualColumns)
        {
            var t = Str(col, "table");
            if (!actualColMap.TryGetValue(t, out var arr)) { arr = new(); actualColMap[t] = arr; }
            arr.Add(new ParsedColumn { Name = Str(col, "name"), Type = Str(col, "type"), DefaultKind = Str(col, "defaultKind"), DefaultExpression = Str(col, "defaultExpression") });
        }

        var diffs = new List<TableDiff>();
        foreach (var (tableName, expected) in expectedTables)
        {
            if (!actualTableMap.TryGetValue(tableName, out var actualTable))
            {
                diffs.Add(new TableDiff { TableName = tableName, Status = "missing", MissingColumns = expected.Columns });
                continue;
            }

            var actualCols = actualColMap.TryGetValue(tableName, out var ac) ? ac : new List<ParsedColumn>();
            var actualColByName = actualCols.ToDictionary(c => c.Name);

            var missingColumns = new List<ParsedColumn>();
            var typeChanges = new List<FieldDiff>();
            var defaultChanges = new List<FieldDiff>();

            foreach (var expCol in expected.Columns)
            {
                if (!actualColByName.TryGetValue(expCol.Name, out var actual))
                {
                    missingColumns.Add(expCol);
                }
                else
                {
                    if (ChDdlParser.NormalizeType(expCol.Type) != ChDdlParser.NormalizeType(actual.Type))
                        typeChanges.Add(new FieldDiff { Name = expCol.Name, Expected = expCol.Type, Actual = actual.Type });
                    var expDef = string.Join(" ", new[] { expCol.DefaultKind, expCol.DefaultExpression }.Where(s => !string.IsNullOrEmpty(s)));
                    var actDef = string.Join(" ", new[] { actual.DefaultKind, actual.DefaultExpression }.Where(s => !string.IsNullOrEmpty(s)));
                    if (ChDdlParser.NormalizeDefault(expDef) != ChDdlParser.NormalizeDefault(actDef))
                        defaultChanges.Add(new FieldDiff { Name = expCol.Name, Expected = string.IsNullOrEmpty(expDef) ? "(none)" : expDef, Actual = string.IsNullOrEmpty(actDef) ? "(none)" : actDef });
                }
            }

            var expectedColNames = expected.Columns.Select(c => c.Name).ToHashSet();
            var extraColumns = actualCols.Where(c => !expectedColNames.Contains(c.Name)).Select(c => c.Name).ToList();

            var actualEnginePart = ChDdlParser.ExtractEnginePart(Str(actualTable, "engineFull"));
            var engineDiff = ChDdlParser.NormalizeEngine(expected.EngineFull) != ChDdlParser.NormalizeEngine(actualEnginePart)
                ? new FieldDiff { Name = "", Expected = expected.EngineFull, Actual = actualEnginePart } : null;
            var actualSorting = Str(actualTable, "sortingKey");
            var sortingKeyDiff = !string.IsNullOrEmpty(expected.SortingKey) && ChDdlParser.NormalizeKey(expected.SortingKey) != ChDdlParser.NormalizeKey(actualSorting)
                ? new FieldDiff { Name = "", Expected = expected.SortingKey, Actual = actualSorting } : null;
            var actualPartition = Str(actualTable, "partitionKey");
            var partitionKeyDiff = !string.IsNullOrEmpty(expected.PartitionKey) && ChDdlParser.NormalizeKey(expected.PartitionKey) != ChDdlParser.NormalizeKey(actualPartition)
                ? new FieldDiff { Name = "", Expected = expected.PartitionKey, Actual = actualPartition } : null;

            var actualTtl = ChDdlParser.ExtractTtlFromCreateQuery(Str(actualTable, "createTableQuery"));
            var ttlDiff = (!string.IsNullOrEmpty(expected.Ttl) || !string.IsNullOrEmpty(actualTtl)) && ChDdlParser.NormalizeTtl(expected.Ttl) != ChDdlParser.NormalizeTtl(actualTtl)
                ? new FieldDiff { Name = "", Expected = string.IsNullOrEmpty(expected.Ttl) ? "(none)" : expected.Ttl, Actual = string.IsNullOrEmpty(actualTtl) ? "(none)" : actualTtl } : null;

            var hasDrift = missingColumns.Count > 0 || typeChanges.Count > 0 || defaultChanges.Count > 0 || extraColumns.Count > 0 || engineDiff != null || sortingKeyDiff != null || partitionKeyDiff != null || ttlDiff != null;
            diffs.Add(new TableDiff
            {
                TableName = tableName, Status = hasDrift ? "drift" : "ok",
                MissingColumns = missingColumns, TypeChanges = typeChanges, DefaultChanges = defaultChanges, ExtraColumns = extraColumns,
                EngineDiff = engineDiff, SortingKeyDiff = sortingKeyDiff, PartitionKeyDiff = partitionKeyDiff, TtlDiff = ttlDiff,
            });
        }

        var expectedNames = expectedTables.Keys.ToHashSet();
        var unexpectedTables = actualTables.Select(t => Str(t, "name")).Where(n => !expectedNames.Contains(n)).ToList();

        var actualMvMap = actualMvs.ToDictionary(mv => Str(mv, "name"));
        var mvDiffs = new List<MvDiff>();
        foreach (var expected in expectedMvs)
        {
            if (!actualMvMap.TryGetValue(expected.Name, out var actual))
            {
                mvDiffs.Add(new MvDiff { Name = expected.Name, Status = "missing" });
                continue;
            }
            var actualCreate = Str(actual, "createTableQuery");
            var actualTo = ChDdlParser.ExtractMvToTable(actualCreate);
            var toTableDiff = !string.IsNullOrEmpty(expected.ToTable) && !string.IsNullOrEmpty(actualTo) && ChDdlParser.NormalizeKey(expected.ToTable) != ChDdlParser.NormalizeKey(actualTo)
                ? new FieldDiff { Name = "", Expected = expected.ToTable, Actual = actualTo } : null;
            var actualSelect = ChDdlParser.NormalizeMvSelect(ChDdlParser.ExtractMvSelect(actualCreate));
            var expectedSelect = ChDdlParser.NormalizeMvSelect(expected.SelectBody);
            var selectDiff = !string.IsNullOrEmpty(expectedSelect) && !string.IsNullOrEmpty(actualSelect) && expectedSelect != actualSelect
                ? new FieldDiff { Name = "", Expected = expected.SelectBody, Actual = ChDdlParser.ExtractMvSelect(actualCreate) } : null;
            var hasDrift = toTableDiff != null || selectDiff != null;
            mvDiffs.Add(new MvDiff { Name = expected.Name, Status = hasDrift ? "drift" : "ok", ToTableDiff = toTableDiff, SelectDiff = selectDiff });
        }

        var expectedMvNames = expectedMvs.Select(mv => mv.Name).ToHashSet();
        var unexpectedMvs = actualMvs.Select(mv => Str(mv, "name")).Where(n => !expectedMvNames.Contains(n)).ToList();

        return new SchemaDiffResult { Database = currentDb, Diffs = diffs, UnexpectedTables = unexpectedTables, MvDiffs = mvDiffs, UnexpectedMvs = unexpectedMvs };
    }

    // ========== 执行 DDL ==========

    public async Task<object> ExecuteDdlAsync()
    {
        var content = ReadDdlFile();
        var currentDb = Db;
        var statements = ChDdlParser.SplitSqlStatements(content);

        var total = statements.Count;
        var executed = 0;
        var skipped = 0;
        var warnings = new List<string>();
        var errors = new List<object>();
        var skippedCloneTables = new HashSet<string>();

        foreach (var stmt in statements)
        {
            var targetDb = ChDdlParser.ExtractTargetDatabase(stmt);

            if (global::System.Text.RegularExpressions.Regex.IsMatch(stmt, @"^\s*CREATE\s+DATABASE\b", global::System.Text.RegularExpressions.RegexOptions.IgnoreCase)) { skipped++; continue; }
            if (targetDb != null && targetDb != currentDb) { skipped++; continue; }
            if (targetDb == null) { skipped++; continue; }

            var alterDbTable = global::System.Text.RegularExpressions.Regex.Match(stmt, @"ALTER\s+TABLE\s+(\w+\.\w+)", global::System.Text.RegularExpressions.RegexOptions.IgnoreCase);
            if (alterDbTable.Success && skippedCloneTables.Contains(alterDbTable.Groups[1].Value)) { skipped++; continue; }

            var cloneMatch = global::System.Text.RegularExpressions.Regex.Match(stmt, @"CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+\.\w+)\s+AS\s+(\w+)\.(\w+)", global::System.Text.RegularExpressions.RegexOptions.IgnoreCase);
            if (cloneMatch.Success)
            {
                var fullTarget = cloneMatch.Groups[1].Value;
                var sourceDb = cloneMatch.Groups[2].Value;
                var sourceTable = cloneMatch.Groups[3].Value;
                var sourceKey = $"{sourceDb}.{sourceTable}";
                var sourceStmt = statements.FirstOrDefault(s =>
                {
                    var m = global::System.Text.RegularExpressions.Regex.Match(s, @"CREATE\s+TABLE\s+(?:IF\s+NOT\s+EXISTS\s+)?(\w+\.\w+)\s*\(", global::System.Text.RegularExpressions.RegexOptions.IgnoreCase);
                    return m.Success && m.Groups[1].Value == sourceKey;
                });
                if (sourceStmt != null)
                {
                    var rewritten = global::System.Text.RegularExpressions.Regex.Replace(sourceStmt, $@"\b{sourceDb}\.{sourceTable}\b", fullTarget);
                    try { await _ch.CommandAsync(rewritten); executed++; continue; }
                    catch (Exception e)
                    {
                        _logger.LogWarning(e, "ClickHouse 建表(clone)失败");
                        errors.Add(new { sql = rewritten.Length > 200 ? rewritten[..200] + "..." : rewritten, error = e.Message });
                        skippedCloneTables.Add(fullTarget);
                        continue;
                    }
                }
                skipped++;
                skippedCloneTables.Add(fullTarget);
                warnings.Add($"跳过: DDL 中无 {sourceKey} 的完整建表定义");
                continue;
            }

            try { await _ch.CommandAsync(stmt); executed++; }
            catch (Exception e)
            {
                _logger.LogWarning(e, "ClickHouse DDL 执行失败");
                errors.Add(new { sql = stmt.Length > 200 ? stmt[..200] + "..." : stmt, error = e.Message });
            }
        }

        // 自动补列
        var diff = await GetSchemaDiffAsync();
        foreach (var tableDiff in diff.Diffs)
        {
            if (tableDiff.Status == "missing") continue;
            foreach (var col in tableDiff.MissingColumns)
            {
                var defaultClause = !string.IsNullOrEmpty(col.DefaultKind) ? $" {col.DefaultKind} {col.DefaultExpression}" : "";
                var alterSql = $"ALTER TABLE `{currentDb}`.`{tableDiff.TableName}` ADD COLUMN IF NOT EXISTS `{col.Name}` {col.Type}{defaultClause}";
                total++;
                try { await _ch.CommandAsync(alterSql); executed++; }
                catch (Exception e) { _logger.LogWarning(e, "ClickHouse 补列失败"); errors.Add(new { sql = alterSql, error = e.Message }); }
            }
            foreach (var tc in tableDiff.TypeChanges)
                warnings.Add($"{tableDiff.TableName}.{tc.Name} 类型不一致(期望 {tc.Expected}, 实际 {tc.Actual}), 需手动 MODIFY COLUMN");
            foreach (var dc in tableDiff.DefaultChanges)
                warnings.Add($"{tableDiff.TableName}.{dc.Name} 默认值不一致(期望 {dc.Expected}, 实际 {dc.Actual}), 需手动 MODIFY COLUMN");
            if (tableDiff.EngineDiff != null)
                warnings.Add($"{tableDiff.TableName} 引擎不一致(期望 {tableDiff.EngineDiff.Expected}, 实际 {tableDiff.EngineDiff.Actual}), 需手动重建表");
            if (tableDiff.SortingKeyDiff != null)
                warnings.Add($"{tableDiff.TableName} 排序键不一致(期望 {tableDiff.SortingKeyDiff.Expected}, 实际 {tableDiff.SortingKeyDiff.Actual}), 需手动重建表");
            if (tableDiff.PartitionKeyDiff != null)
                warnings.Add($"{tableDiff.TableName} 分区键不一致(期望 {tableDiff.PartitionKeyDiff.Expected}, 实际 {tableDiff.PartitionKeyDiff.Actual}), 需手动重建表");
            if (tableDiff.TtlDiff != null)
                warnings.Add($"{tableDiff.TableName} TTL 不一致(期望 {tableDiff.TtlDiff.Expected}, 实际 {tableDiff.TtlDiff.Actual}), 需手动 MODIFY TTL");
            if (tableDiff.ExtraColumns.Count > 0)
                warnings.Add($"{tableDiff.TableName} 实际多出列 {string.Join(", ", tableDiff.ExtraColumns)}(DDL 未定义, 不自动删除)");
        }

        foreach (var mv in diff.MvDiffs)
        {
            if (mv.Status == "missing")
                warnings.Add($"物化视图 {mv.Name} 缺失(DDL 有定义但库中没有), 需手动创建");
            else if (mv.Status == "drift")
            {
                if (mv.ToTableDiff != null) warnings.Add($"物化视图 {mv.Name} 目标表不一致(期望 {mv.ToTableDiff.Expected}, 实际 {mv.ToTableDiff.Actual}), 需手动重建");
                if (mv.SelectDiff != null) warnings.Add($"物化视图 {mv.Name} SELECT 不一致, 需手动重建");
            }
        }
        if (diff.UnexpectedTables.Count > 0) warnings.Add($"DDL 外的额外表: {string.Join(", ", diff.UnexpectedTables)}(不自动删除)");
        if (diff.UnexpectedMvs.Count > 0) warnings.Add($"DDL 外的额外物化视图: {string.Join(", ", diff.UnexpectedMvs)}(不自动删除)");

        _logger.LogInformation("DDL 执行完成: executed={Executed}, skipped={Skipped}, warnings={Warnings}, errors={Errors}", executed, skipped, warnings.Count, errors.Count);
        return new { total, executed, skipped, warnings, errors };
    }
}
