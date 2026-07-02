using SqlSugar;

namespace QAdmin.Entities;

// 表大小快照（资源监控采集，每 6 小时一次），对应表 sys_table_size_snapshot
// 对齐 NestJS MonTableSizeSnapshot；日志/采集表，不继承 BaseEntity
[SugarTable("sys_table_size_snapshot")]
public class SysTableSizeSnapshot
{
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    [SugarColumn(ColumnName = "snapshot_at")]
    public DateTime SnapshotAt { get; set; }

    [SugarColumn(ColumnName = "table_name")]
    public string TableName { get; set; } = "";

    [SugarColumn(ColumnName = "table_rows")]
    public long TableRows { get; set; }

    [SugarColumn(ColumnName = "data_size_mb")]
    public decimal DataSizeMb { get; set; }

    [SugarColumn(ColumnName = "index_size_mb")]
    public decimal IndexSizeMb { get; set; }
}
