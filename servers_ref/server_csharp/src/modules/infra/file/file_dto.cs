using System.ComponentModel.DataAnnotations;

using QAdmin.Common;
using QAdmin.Entities;

namespace QAdmin.Modules.Infra;

// 新增存储配置（对齐 NestJS ReqAddFileConfigDto = OmitType(FileConfig,['id'])）
public class ReqAddFileConfig
{
    [Required] public string Name { get; set; } = "";
    // 对齐 NestJS @IsIn(['local','s3','ftp','sftp'])
    [Required] [RegularExpression("^(local|s3|ftp|sftp)$")] public string Storage { get; set; } = "local";
    public StorageConfig Config { get; set; } = new();
    // master 可空，service 缺省按 '0'（对齐 NestJS dto.master ?? '0'）
    public string? Master { get; set; }
}

// 编辑存储配置（对齐 NestJS ReqUpdateFileConfigDto = Add + id）
public sealed class ReqUpdateFileConfig : ReqAddFileConfig
{
    public int Id { get; set; }
}

// 分页查询存储配置
public sealed class ReqFileConfigList : PageQuery
{
    public string? Name { get; set; }
}

// 分页查询文件
public sealed class ReqFileList : PageQuery
{
    public string? Name { get; set; }
}
