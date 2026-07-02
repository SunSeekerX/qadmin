using System.Data;
using SqlSugar;
using QAdmin.Common;
using QAdmin.Config;
using QAdmin.Entities;

namespace QAdmin.Modules.Tool;

// 代码生成服务，逐字对齐 NestJS gen.service.ts
public sealed class GenService
{
    private readonly ISqlSugarClient _db;
    private readonly AppConfig _cfg;

    public GenService(ISqlSugarClient db, AppConfig cfg) { _db = db; _cfg = cfg; }

    private string DbName => _cfg.Db.Database;

    // 已导入的生成表分页（tableName/tableComment 模糊，table_id DESC）
    public async Task<PageResult<GenTable>> ListAsync(ReqGenTableList dto)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<GenTable>()
            .WhereIF(!string.IsNullOrEmpty(dto.TableName), t => t.TableName.Contains(dto.TableName!))
            .WhereIF(!string.IsNullOrEmpty(dto.TableComment), t => t.TableComment.Contains(dto.TableComment!))
            .OrderBy(t => t.TableId, OrderByType.Desc)
            .ToPageListAsync(dto.PageNum, dto.PageSize, total);
        return new PageResult<GenTable>(rows, total);
    }

    // 数据库中尚未导入的表（读 information_schema，手动分页，对齐 NestJS slice）
    public async Task<PageResult<Dictionary<string, object?>>> ListDbTablesAsync(ReqDbTableList dto)
    {
        var pars = new List<SugarParameter> { new("@schema", DbName) };
        var sql =
            "SELECT table_name AS tableName, table_comment AS tableComment, create_time AS createTime " +
            "FROM information_schema.tables " +
            "WHERE table_schema = @schema AND table_name NOT IN ('gen_table', 'gen_table_column') " +
            "AND table_name NOT IN (SELECT table_name FROM gen_table)";
        if (!string.IsNullOrEmpty(dto.TableName))
        {
            sql += " AND table_name LIKE @tableName";
            pars.Add(new SugarParameter("@tableName", $"%{dto.TableName}%"));
        }
        if (!string.IsNullOrEmpty(dto.TableComment))
        {
            sql += " AND table_comment LIKE @tableComment";
            pars.Add(new SugarParameter("@tableComment", $"%{dto.TableComment}%"));
        }
        sql += " ORDER BY create_time DESC";
        var dt = await _db.Ado.GetDataTableAsync(sql, pars.ToArray());
        var all = ToList(dt);
        var skip = dto.Offset < 0 ? 0 : dto.Offset;
        var take = dto.Limit < 1 ? 10 : dto.Limit;
        var page = all.Skip(skip).Take(take).ToList();
        return new PageResult<Dictionary<string, object?>>(page, all.Count);
    }

    // 表 + 字段详情（columns 按 sort ASC）
    public async Task<GenTable> GetInfoAsync(long tableId)
    {
        var table = await _db.Queryable<GenTable>().Where(t => t.TableId == tableId).FirstAsync()
            ?? throw new ApiException("生成配置不存在");
        table.Columns = await _db.Queryable<GenTableColumn>()
            .Where(c => c.TableId == tableId).OrderBy(c => c.Sort).ToListAsync();
        return table;
    }

    // 导入表（从 DB 读结构，建 gen_table + gen_table_column）
    public async Task ImportTablesAsync(List<string> tableNames)
    {
        foreach (var tableName in tableNames)
        {
            var exist = await _db.Queryable<GenTable>().Where(t => t.TableName == tableName).FirstAsync();
            if (exist != null) continue;
            var metaDt = await _db.Ado.GetDataTableAsync(
                "SELECT table_comment AS tableComment FROM information_schema.tables WHERE table_schema = @schema AND table_name = @name",
                new SugarParameter("@schema", DbName), new SugarParameter("@name", tableName));
            var meta = ToList(metaDt);
            var tableComment = meta.Count > 0 && meta[0].TryGetValue("tableComment", out var tc) ? tc?.ToString() ?? "" : "";
            var businessName = GenUtils.ToCamelCase(GenUtils.StripTablePrefix(tableName));
            var now = TimeUtil.NowUtc;
            var table = new GenTable
            {
                TableName = tableName,
                TableComment = tableComment,
                ClassName = GenUtils.ToPascalCase(GenUtils.StripTablePrefix(tableName)),
                BusinessName = businessName,
                ModuleName = "system",
                FunctionName = string.IsNullOrEmpty(tableComment) ? businessName : tableComment,
                FunctionAuthor = "",
                TplCategory = "crud",
                PackageName = "",
                GenType = "0",
                GenPath = "/",
                TreeCode = "",
                TreeParentCode = "",
                TreeName = "",
                SubTableName = "",
                SubTableFkName = "",
                CreateTime = now,
                UpdateTime = now,
            };
            var tableId = await _db.Insertable(table).ExecuteReturnBigIdentityAsync();
            var dbCols = await ReadDbColumnsAsync(tableName);
            var columnEntities = dbCols.Select((col, idx) => BuildColumn(tableId, col, idx + 1)).ToList();
            if (columnEntities.Count > 0) await _db.Insertable(columnEntities).ExecuteCommandAsync();
        }
    }

    // 修改生成配置（表字段 + 各列配置）
    public async Task UpdateAsync(UpdateGenTable dto)
    {
        var exist = await _db.Queryable<GenTable>().Where(t => t.TableId == dto.TableId).FirstAsync()
            ?? throw new ApiException("生成配置不存在");
        var now = TimeUtil.NowUtc;
        await _db.Updateable<GenTable>()
            .SetColumns(t => new GenTable
            {
                TableComment = dto.TableComment,
                ClassName = dto.ClassName,
                FunctionName = dto.FunctionName,
                FunctionAuthor = dto.FunctionAuthor,
                Remark = dto.Remark,
                GenType = dto.GenType,
                GenPath = dto.GenPath,
                ModuleName = dto.ModuleName,
                BusinessName = dto.BusinessName,
                PackageName = dto.PackageName,
                ParentMenuId = dto.ParentMenuId,
                TplCategory = dto.TplCategory,
                TreeCode = dto.TreeCode,
                TreeName = dto.TreeName,
                TreeParentCode = dto.TreeParentCode,
                SubTableName = dto.SubTableName,
                SubTableFkName = dto.SubTableFkName,
                UpdateTime = now,
            })
            .Where(t => t.TableId == dto.TableId).ExecuteCommandAsync();
        foreach (var col in dto.Columns ?? new List<GenTableColumn>())
        {
            if (col.ColumnId == 0) continue;
            await _db.Updateable<GenTableColumn>()
                .SetColumns(c => new GenTableColumn
                {
                    ColumnComment = col.ColumnComment,
                    JavaType = col.JavaType,
                    JavaField = col.JavaField,
                    IsInsert = col.IsInsert,
                    IsEdit = col.IsEdit,
                    IsList = col.IsList,
                    IsQuery = col.IsQuery,
                    IsRequired = col.IsRequired,
                    QueryType = col.QueryType,
                    HtmlType = col.HtmlType,
                    DictType = col.DictType,
                    Sort = col.Sort,
                    UpdateTime = now,
                })
                .Where(c => c.ColumnId == col.ColumnId).ExecuteCommandAsync();
        }
    }

    // 删除生成配置（表 + 字段）
    public async Task DeleteAsync(List<long> tableIds)
    {
        await _db.Deleteable<GenTable>().Where(t => tableIds.Contains(t.TableId)).ExecuteCommandAsync();
        await _db.Deleteable<GenTableColumn>().Where(c => tableIds.Contains(c.TableId)).ExecuteCommandAsync();
    }

    // 预览：返回 { 相对路径: 源码 }（保序）
    public async Task<Dictionary<string, string>> PreviewAsync(long tableId)
    {
        var table = await GetInfoAsync(tableId);
        var files = GenTemplates.RenderAll(table, table.Columns ?? new List<GenTableColumn>());
        // 保持插入序，序列化为有序 JSON 对象
        var result = new Dictionary<string, string>();
        foreach (var kv in files) result[kv.Key] = kv.Value;
        return result;
    }

    // 生成到磁盘：gen_type=1 写 genPath，否则写 codegen-output/<业务名>（对齐 NestJS）
    public async Task<string> GenCodeAsync(string tableName)
    {
        var table = await _db.Queryable<GenTable>().Where(t => t.TableName == tableName).FirstAsync()
            ?? throw new ApiException("未导入该表，请先导入");
        table.Columns = await _db.Queryable<GenTableColumn>()
            .Where(c => c.TableId == table.TableId).OrderBy(c => c.Sort).ToListAsync();
        var files = GenTemplates.RenderAll(table, table.Columns);
        var outDir = ResolveOutDir(table);
        foreach (var kv in files)
        {
            var full = Path.Combine(outDir, kv.Key.Replace('/', Path.DirectorySeparatorChar));
            Directory.CreateDirectory(Path.GetDirectoryName(full)!);
            await File.WriteAllTextAsync(full, kv.Value);
        }
        return outDir;
    }

    // 生成输出目录限定在沙箱根(codegen-output)内：genType=1 的 genPath 作为沙箱内子路径解析，
    // 禁止用绝对路径 / .. 逃逸沙箱（防"代码生成权限"放大成服务端任意路径写文件），对齐 NestJS resolveOutDir
    private static string ResolveOutDir(GenTable table)
    {
        var sandboxRoot = Path.GetFullPath(Path.Combine(Directory.GetCurrentDirectory(), "codegen-output"));
        var sub = table.GenType == "1" && !string.IsNullOrEmpty(table.GenPath) && table.GenPath != "/"
            ? table.GenPath!.TrimStart('/', '\\')
            : string.IsNullOrEmpty(table.BusinessName) ? "gen" : table.BusinessName!;
        var outDir = Path.GetFullPath(Path.Combine(sandboxRoot, sub));
        if (outDir != sandboxRoot && !outDir.StartsWith(sandboxRoot + Path.DirectorySeparatorChar, StringComparison.Ordinal))
            throw new ApiException("生成路径越界，必须位于 codegen-output 沙箱目录内");
        return outDir;
    }
    public async Task<byte[]> BatchGenCodeAsync(List<string> tableNames)
    {
        if (tableNames.Count == 0) throw new ApiException("未选择要生成的表");
        var tables = await _db.Queryable<GenTable>().Where(t => tableNames.Contains(t.TableName)).ToListAsync();
        if (tables.Count == 0) throw new ApiException("未导入所选表，请先导入");
        using var ms = new MemoryStream();
        using (var zip = new global::System.IO.Compression.ZipArchive(ms, global::System.IO.Compression.ZipArchiveMode.Create, true))
        {
            foreach (var table in tables)
            {
                table.Columns = await _db.Queryable<GenTableColumn>()
                    .Where(c => c.TableId == table.TableId).OrderBy(c => c.Sort).ToListAsync();
                var files = GenTemplates.RenderAll(table, table.Columns);
                foreach (var kv in files)
                {
                    var entry = zip.CreateEntry(kv.Key, global::System.IO.Compression.CompressionLevel.Optimal);
                    using var sw = new StreamWriter(entry.Open());
                    await sw.WriteAsync(kv.Value);
                }
            }
        }
        return ms.ToArray();
    }

    // 生成 zip 字节（额外便利：把 renderAll 产物打成 zip，供下载用；NestJS 无此端点，仅 controller 可选启用）
    public async Task<byte[]> GenZipAsync(long tableId)
    {
        var table = await GetInfoAsync(tableId);
        var files = GenTemplates.RenderAll(table, table.Columns ?? new List<GenTableColumn>());
        using var ms = new MemoryStream();
        using (var zip = new global::System.IO.Compression.ZipArchive(ms, global::System.IO.Compression.ZipArchiveMode.Create, true))
        {
            foreach (var kv in files)
            {
                var entry = zip.CreateEntry(kv.Key, global::System.IO.Compression.CompressionLevel.Optimal);
                using var sw = new StreamWriter(entry.Open());
                await sw.WriteAsync(kv.Value);
            }
        }
        return ms.ToArray();
    }

    // 同步数据库：新增列补入，删除列移除，已有列配置保留
    public async Task SynchDbAsync(string tableName)
    {
        var table = await _db.Queryable<GenTable>().Where(t => t.TableName == tableName).FirstAsync()
            ?? throw new ApiException("未导入该表");
        var dbCols = await ReadDbColumnsAsync(tableName);
        var existing = await _db.Queryable<GenTableColumn>().Where(c => c.TableId == table.TableId).ToListAsync();
        var existingNames = existing.Select(c => c.ColumnName).ToHashSet();
        var dbNames = dbCols.Select(c => c.TryGetValue("columnName", out var v) ? v?.ToString() ?? "" : "").ToHashSet();
        var toAdd = dbCols
            .Where(c => !existingNames.Contains(c.TryGetValue("columnName", out var v) ? v?.ToString() ?? "" : ""))
            .Select((c, idx) => BuildColumn(table.TableId, c, existing.Count + idx + 1)).ToList();
        if (toAdd.Count > 0) await _db.Insertable(toAdd).ExecuteCommandAsync();
        var removeIds = existing.Where(c => !dbNames.Contains(c.ColumnName)).Select(c => c.ColumnId).ToList();
        if (removeIds.Count > 0) await _db.Deleteable<GenTableColumn>().Where(c => removeIds.Contains(c.ColumnId)).ExecuteCommandAsync();
    }

    // 读取某表的列结构（information_schema）
    private async Task<List<Dictionary<string, object?>>> ReadDbColumnsAsync(string tableName)
    {
        var dt = await _db.Ado.GetDataTableAsync(
            "SELECT column_name AS columnName, column_comment AS columnComment, column_type AS columnType, " +
            "is_nullable AS isNullable, column_key AS columnKey, extra AS extra " +
            "FROM information_schema.columns WHERE table_schema = @schema AND table_name = @name ORDER BY ordinal_position",
            new SugarParameter("@schema", DbName), new SugarParameter("@name", tableName));
        return ToList(dt);
    }

    // DB 列 → GenTableColumn 实例（含默认勾选/类型推断）
    private static GenTableColumn BuildColumn(long tableId, Dictionary<string, object?> dbCol, int sort)
    {
        var columnName = Str(dbCol, "columnName");
        var columnType = Str(dbCol, "columnType");
        var columnComment = Str(dbCol, "columnComment");
        var columnKey = Str(dbCol, "columnKey");
        var isNullable = Str(dbCol, "isNullable");
        var extra = Str(dbCol, "extra");
        var javaType = GenUtils.MysqlToJavaType(columnType);
        var isPk = columnKey == "PRI" ? "1" : "0";
        var isBase = GenUtils.BaseColumns.Contains(columnName);
        var now = TimeUtil.NowUtc;
        return new GenTableColumn
        {
            TableId = tableId,
            ColumnName = columnName,
            ColumnComment = columnComment,
            ColumnType = columnType,
            JavaType = javaType,
            JavaField = GenUtils.ToCamelCase(columnName),
            IsPk = isPk,
            IsIncrement = extra.Contains("auto_increment") ? "1" : "0",
            IsRequired = isNullable == "NO" && isPk != "1" && !isBase ? "1" : "0",
            IsInsert = isPk == "1" ? "0" : "1",
            IsEdit = isPk == "1" || isBase ? "0" : "1",
            IsList = isBase ? "0" : "1",
            IsQuery = "0",
            QueryType = "EQ",
            HtmlType = GenUtils.InferHtmlType(columnName, javaType, GenUtils.IsTextType(columnType)),
            DictType = "",
            Sort = sort,
            CreateTime = now,
            UpdateTime = now,
        };
    }

    private static string Str(Dictionary<string, object?> row, string key) =>
        row.TryGetValue(key, out var v) ? v?.ToString() ?? "" : "";

    private static List<Dictionary<string, object?>> ToList(DataTable dt)
    {
        var result = new List<Dictionary<string, object?>>(dt.Rows.Count);
        foreach (DataRow row in dt.Rows)
        {
            var d = new Dictionary<string, object?>();
            foreach (DataColumn col in dt.Columns)
                d[col.ColumnName] = row[col] == DBNull.Value ? null : row[col];
            result.Add(d);
        }
        return result;
    }
}
