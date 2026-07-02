using SqlSugar;

namespace QAdmin.Entities;

// 文件存储配置，对齐 NestJS file_config（表 file_config，等价芋道 infra_file_config）
[SugarTable("file_config")]
public class FileConfig : BaseEntity
{
    [SugarColumn(ColumnName = "id", IsPrimaryKey = true, IsIdentity = true)]
    public int Id { get; set; }

    [SugarColumn(ColumnName = "name")]
    public string Name { get; set; } = "";

    // 存储类型（local/s3/ftp/sftp）
    [SugarColumn(ColumnName = "storage")]
    public string Storage { get; set; } = "local";

    // 存储参数 JSON（local: basePath/domain；s3: endpoint/region/bucket/accessKey/secretKey/domain；ftp/sftp: host/port/username/password/basePath/domain）
    [SugarColumn(ColumnName = "config", IsJson = true)]
    public StorageConfig Config { get; set; } = new();

    // 是否主配置（0否 1是），上传走主配置
    [SugarColumn(ColumnName = "master")]
    public string Master { get; set; } = "0";
}

// 存储参数，对齐 NestJS storage/file_storage.ts 的 StorageConfig
public sealed class StorageConfig
{
    public string? BasePath { get; set; }
    public string? Domain { get; set; }
    public string? Endpoint { get; set; }
    public string? Region { get; set; }
    public string? Bucket { get; set; }
    public string? AccessKey { get; set; }
    public string? SecretKey { get; set; }
    // ftp / sftp
    public string? Host { get; set; }
    public int? Port { get; set; }
    public string? Username { get; set; }
    public string? Password { get; set; }
    // FTP：是否允许 separate transfer host（PASV 数据连接落到与控制连接不同主机/IP）；默认 false 拒绝(防 FTP bounce/SSRF)。本端不连 ftp，保留字段防编辑共享配置时被序列化抹除（跨端契约）
    public bool? AllowSeparateTransferHost { get; set; }
}
