using SqlSugar;

namespace QAdmin.Entities;

// 文件记录，对齐 NestJS FileRecord（表名 file，等价芋道 infra_file），程序关联 config_id
[SugarTable("file")]
public class FileRecord : BaseEntity
{
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    // 所属存储配置编号
    [SugarColumn(ColumnName = "config_id")]
    public int ConfigId { get; set; }

    // 原始文件名
    [SugarColumn(ColumnName = "name")]
    public string Name { get; set; } = "";

    // 存储路径（key）
    [SugarColumn(ColumnName = "path")]
    public string Path { get; set; } = "";

    // 访问地址
    [SugarColumn(ColumnName = "url")]
    public string Url { get; set; } = "";

    // 文件类型（MIME）
    [SugarColumn(ColumnName = "type")]
    public string Type { get; set; } = "";

    // 文件大小（字节）
    [SugarColumn(ColumnName = "size")]
    public int Size { get; set; }
}
