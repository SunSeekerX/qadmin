using System.Text.Json.Serialization;

namespace QAdmin.Modules.Monitor;

// Schema diff 结果类型，序列化后字段对齐 NestJS getSchemaDiff 返回结构（camelCase 由全局 JSON 策略处理）。

public sealed class ParsedColumn
{
    public string Name { get; set; } = "";
    public string Type { get; set; } = "";
    public string DefaultKind { get; set; } = "";
    public string DefaultExpression { get; set; } = "";
}

// 字段差异：typeChanges/defaultChanges 带 name；engine/sorting/partition/ttl/mv 差异 name 为 null（不序列化，对齐 NestJS {expected, actual}）
public sealed class FieldDiff
{
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? Name { get; set; }
    public string Expected { get; set; } = "";
    public string Actual { get; set; } = "";
}

public sealed class TableDiff
{
    public string TableName { get; set; } = "";
    public string Status { get; set; } = "ok"; // ok | missing | drift
    public List<ParsedColumn> MissingColumns { get; set; } = new();
    public List<FieldDiff> TypeChanges { get; set; } = new();
    public List<FieldDiff> DefaultChanges { get; set; } = new();
    public List<string> ExtraColumns { get; set; } = new();
    public FieldDiff? EngineDiff { get; set; }
    public FieldDiff? SortingKeyDiff { get; set; }
    public FieldDiff? PartitionKeyDiff { get; set; }
    public FieldDiff? TtlDiff { get; set; }
}

public sealed class MvDiff
{
    public string Name { get; set; } = "";
    public string Status { get; set; } = "ok"; // ok | missing | drift
    public FieldDiff? ToTableDiff { get; set; }
    public FieldDiff? SelectDiff { get; set; }
}

public sealed class SchemaDiffResult
{
    public string Database { get; set; } = "";
    public List<TableDiff> Diffs { get; set; } = new();
    public List<string> UnexpectedTables { get; set; } = new();
    public List<MvDiff> MvDiffs { get; set; } = new();
    public List<string> UnexpectedMvs { get; set; } = new();
}
