using System.Data;
using System.Text.RegularExpressions;
using SqlSugar;
using QAdmin.Common;
using QAdmin.Config;

namespace QAdmin.Modules.Monitor;

// 数据库结构浏览（只读）：表/列/索引/数据/建表语句/库大小
public sealed class DatabaseService
{
    private readonly ISqlSugarClient _db;
    private readonly AppConfig _cfg;
    private static readonly Regex SafeName = new("^[a-zA-Z0-9_]+$", RegexOptions.Compiled);

    public DatabaseService(ISqlSugarClient db, AppConfig cfg) { _db = db; _cfg = cfg; }

    private string Schema => _cfg.Db.Database;

    // 第一道防注入：标识符字符白名单（仅作粗筛，真实存在性由 information_schema 校验）
    private static void Guard(string tableName)
    {
        if (!SafeName.IsMatch(tableName)) throw new ApiException("非法表名");
    }

    // 验证表名真实存在（对齐 NestJS validateTableName）
    private async Task<string> ValidateTableNameAsync(string tableName)
    {
        Guard(tableName);
        var rows = await _db.Ado.SqlQueryAsync<string>(
            "SELECT TABLE_NAME FROM information_schema.TABLES WHERE TABLE_SCHEMA=@s AND TABLE_NAME=@t",
            new SugarParameter("@s", Schema), new SugarParameter("@t", tableName));
        var name = rows.FirstOrDefault();
        if (string.IsNullOrEmpty(name)) throw new ApiException("表不存在");
        return name;
    }

    // 验证列名真实存在于指定表（对齐 NestJS validateColumnName）
    private async Task<string> ValidateColumnNameAsync(string tableName, string columnName)
    {
        Guard(columnName);
        var rows = await _db.Ado.SqlQueryAsync<string>(
            "SELECT COLUMN_NAME FROM information_schema.COLUMNS WHERE TABLE_SCHEMA=@s AND TABLE_NAME=@t AND COLUMN_NAME=@c",
            new SugarParameter("@s", Schema), new SugarParameter("@t", tableName), new SugarParameter("@c", columnName));
        var name = rows.FirstOrDefault();
        if (string.IsNullOrEmpty(name)) throw new ApiException("列不存在");
        return name;
    }

    // 主键列名列表（支持复合主键，用于稳定排序兜底，对齐 NestJS getPrimaryKeyColumns）
    private async Task<List<string>> GetPrimaryKeyColumnsAsync(string tableName)
    {
        return await _db.Ado.SqlQueryAsync<string>(
            "SELECT COLUMN_NAME FROM information_schema.KEY_COLUMN_USAGE WHERE TABLE_SCHEMA=@s AND TABLE_NAME=@t AND CONSTRAINT_NAME='PRIMARY' ORDER BY ORDINAL_POSITION",
            new SugarParameter("@s", Schema), new SugarParameter("@t", tableName));
    }

    public async Task<List<Dictionary<string, object?>>> TablesAsync()
    {
        var dt = await _db.Ado.GetDataTableAsync(
            "SELECT table_name AS tableName, table_comment AS tableComment, table_rows AS tableRows, " +
            "ROUND((data_length+index_length)/1024/1024,2) AS sizeMb, create_time AS createTime " +
            "FROM information_schema.tables WHERE table_schema=@s ORDER BY table_name",
            new { s = Schema });
        return ToList(dt);
    }

    public async Task<object> SizeAsync()
    {
        var dt = await _db.Ado.GetDataTableAsync(
            "SELECT ROUND(SUM(data_length+index_length)/1024/1024,2) AS sizeMb, COUNT(*) AS tableCount " +
            "FROM information_schema.tables WHERE table_schema=@s", new { s = Schema });
        var row = ToList(dt).FirstOrDefault() ?? new();
        return row;
    }

    public async Task<List<Dictionary<string, object?>>> ColumnsAsync(string tableName)
    {
        var safe = await ValidateTableNameAsync(tableName);
        var dt = await _db.Ado.GetDataTableAsync(
            "SELECT column_name AS columnName, column_type AS columnType, is_nullable AS isNullable, " +
            "column_key AS columnKey, column_default AS columnDefault, column_comment AS columnComment, extra AS extra " +
            "FROM information_schema.columns WHERE table_schema=@s AND table_name=@t ORDER BY ordinal_position",
            new { s = Schema, t = safe });
        return ToList(dt);
    }

    public async Task<List<Dictionary<string, object?>>> IndexesAsync(string tableName)
    {
        var safe = await ValidateTableNameAsync(tableName);
        var dt = await _db.Ado.GetDataTableAsync($"SHOW INDEX FROM `{safe}`");
        return ToList(dt);
    }

    // 表数据（分页+排序+过滤），对齐 NestJS getTableData
    public async Task<object> DataAsync(string tableName, ReqMonTableDataDto dto)
    {
        var safe = await ValidateTableNameAsync(tableName);

        // WHERE 子句（过滤）
        var whereClause = "";
        var pars = new List<SugarParameter>();
        if (!string.IsNullOrEmpty(dto.FilterColumn) && !string.IsNullOrEmpty(dto.FilterValue))
        {
            var safeCol = await ValidateColumnNameAsync(safe, dto.FilterColumn);
            if (dto.FilterMode == "exact")
            {
                whereClause = $"WHERE `{safeCol}` = @fv";
                pars.Add(new SugarParameter("@fv", dto.FilterValue));
            }
            else
            {
                whereClause = $"WHERE `{safeCol}` LIKE @fv";
                pars.Add(new SugarParameter("@fv", $"%{dto.FilterValue}%"));
            }
        }

        // ORDER BY 子句（始终追加全部主键列兜底保证稳定排序）
        var pkCols = await GetPrimaryKeyColumnsAsync(safe);
        var orderClause = "";
        if (!string.IsNullOrEmpty(dto.OrderByColumn))
        {
            var safeOrderCol = await ValidateColumnNameAsync(safe, dto.OrderByColumn);
            var direction = dto.IsAsc == "ascending" ? "ASC" : "DESC";
            var pkExtra = pkCols.Where(c => c != safeOrderCol).ToList();
            var suffix = pkExtra.Count > 0 ? ", " + string.Join(", ", pkExtra.Select(c => $"`{c}` {direction}")) : "";
            orderClause = $"ORDER BY `{safeOrderCol}` {direction}{suffix}";
        }
        else if (pkCols.Count > 0)
        {
            orderClause = "ORDER BY " + string.Join(", ", pkCols.Select(c => $"`{c}` ASC"));
        }

        // COUNT 查询
        var total = Convert.ToInt64(await _db.Ado.GetScalarAsync(
            $"SELECT COUNT(*) FROM `{safe}` {whereClause}", pars.ToArray()));

        // 数据查询（分页）
        var dataPars = new List<SugarParameter>(pars) { new("@take", dto.Take), new("@skip", dto.Skip) };
        var dt = await _db.Ado.GetDataTableAsync(
            $"SELECT * FROM `{safe}` {whereClause} {orderClause} LIMIT @take OFFSET @skip", dataPars.ToArray());
        var rows = ToList(dt);

        // 列名列表（空表时从 information_schema 获取）
        List<string> columns;
        if (rows.Count > 0)
        {
            columns = rows[0].Keys.ToList();
        }
        else
        {
            columns = await _db.Ado.SqlQueryAsync<string>(
                "SELECT COLUMN_NAME FROM information_schema.COLUMNS WHERE TABLE_SCHEMA=@s AND TABLE_NAME=@t ORDER BY ORDINAL_POSITION",
                new SugarParameter("@s", Schema), new SugarParameter("@t", safe));
        }

        return new { rows, total, columns };
    }

    public async Task<object> CreateSqlAsync(string tableName)
    {
        var safe = await ValidateTableNameAsync(tableName);
        var dt = await _db.Ado.GetDataTableAsync($"SHOW CREATE TABLE `{safe}`");
        var list = ToList(dt);
        // 第二列是建表语句（列名 "Create Table"）
        var createSql = list.Count == 0 ? "" :
            (list[0].TryGetValue("Create Table", out var v) ? v?.ToString() ?? "" : list[0].Values.Skip(1).FirstOrDefault()?.ToString() ?? "");
        return new { tableName = safe, createSql };
    }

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
