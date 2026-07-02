using System.Text.RegularExpressions;
using SqlSugar;
using QAdmin.Common;
using QAdmin.Config;
using QAdmin.Entities;

namespace QAdmin.Modules.Infra;

// 文件管理：存储配置 CRUD + 上传/下载 + 文件记录分页/删除（对齐 NestJS FileService）
public sealed class FileService
{
    private readonly ISqlSugarClient _db;
    private readonly AppConfig _cfg;
    // 存储类型白名单：源头封堵未知值写入共享表（对齐 NestJS @IsIn）
    private static readonly HashSet<string> Storages = new() { "local", "s3", "ftp", "sftp" };

    public FileService(ISqlSugarClient db, AppConfig cfg)
    {
        _db = db;
        _cfg = cfg;
    }

    // 主配置：master='1'；未配置即报错（对齐 NestJS getMasterConfig）
    public async Task<FileConfig> GetMasterConfigAsync()
    {
        var master = await _db.Queryable<FileConfig>().Where(c => c.Master == "1").FirstAsync();
        if (master == null) throw new ApiException("未配置主文件存储，请先在文件配置中设置主配置");
        return master;
    }

    private IFileStorage CreateStorage(FileConfig config) =>
        StorageFactory.Create(config.Storage, config.Config, _cfg.App.UploadPath);

    // 上传：走主配置，按日期+UUID 生成 key，落存储 + 记录（对齐 NestJS upload）
    public async Task<FileRecord> UploadAsync(string originalName, byte[] content, string mime, int size)
    {
        var config = await GetMasterConfigAsync();
        var storage = CreateStorage(config);
        var ext = Path.GetExtension(originalName);
        // 对齐 NestJS：DateTime.now().toFormat('yyyy/MM/dd') + nanoid(21) + ext，服务器 UTC
        var storagePath = $"{DateTime.UtcNow:yyyy/MM/dd}/{CryptoUtil.NanoId()}{ext}";
        var url = await storage.UploadAsync(storagePath, content, mime);
        var now = TimeUtil.NowUtc;
        var record = new FileRecord
        {
            ConfigId = config.Id, Name = originalName, Path = storagePath, Url = url,
            Type = mime, Size = size, CreateTime = now, UpdateTime = now,
        };
        record.Id = await _db.Insertable(record).ExecuteReturnIdentityAsync();
        return record;
    }

    // 下载：取记录对应存储的内容（对齐 NestJS getContent）
    public async Task<(FileRecord record, byte[] content)> GetContentAsync(int id)
    {
        var record = await _db.Queryable<FileRecord>().Where(r => r.Id == id).FirstAsync()
            ?? throw new ApiException("文件不存在");
        var config = await _db.Queryable<FileConfig>().Where(c => c.Id == record.ConfigId).FirstAsync()
            ?? throw new ApiException("文件存储配置不存在");
        var content = await CreateStorage(config).GetContentAsync(record.Path);
        return (record, content);
    }

    // 分页查询文件（name 模糊，id 降序）
    public async Task<PageResult<FileRecord>> FileListAsync(ReqFileList req)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<FileRecord>()
            .WhereIF(!string.IsNullOrEmpty(req.Name), r => r.Name.Contains(req.Name!))
            .OrderBy(r => r.Id, OrderByType.Desc)
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        return new PageResult<FileRecord>(rows, total);
    }

    // 删除文件：先删存储再删记录（对齐 NestJS deleteFile）
    public async Task DeleteFileAsync(List<int> idArr)
    {
        var records = await _db.Queryable<FileRecord>().Where(r => idArr.Contains(r.Id)).ToListAsync();
        var configIds = records.Select(r => r.ConfigId).Distinct().ToList();
        var configs = await _db.Queryable<FileConfig>().Where(c => configIds.Contains(c.Id)).ToListAsync();
        var configMap = configs.ToDictionary(c => c.Id);
        foreach (var record in records)
            if (configMap.TryGetValue(record.ConfigId, out var config))
                await CreateStorage(config).DeleteAsync(record.Path);
        await _db.Deleteable<FileRecord>().Where(r => idArr.Contains(r.Id)).ExecuteCommandAsync();
    }

    // ========== 存储配置 ==========

    public async Task AddConfigAsync(ReqAddFileConfig dto)
    {
        if (!Storages.Contains(dto.Storage)) throw new ApiException($"不支持的存储类型: {dto.Storage}");
        var now = TimeUtil.NowUtc;
        var config = new FileConfig
        {
            Name = dto.Name, Storage = dto.Storage, Config = dto.Config,
            // 对齐 NestJS：dto.master ?? '0'
            Master = dto.Master ?? "0",
            CreateTime = now, UpdateTime = now,
        };
        await _db.Insertable(config).ExecuteCommandAsync();
    }

    public async Task UpdateConfigAsync(ReqUpdateFileConfig dto)
    {
        if (!Storages.Contains(dto.Storage)) throw new ApiException($"不支持的存储类型: {dto.Storage}");
        var exist = await _db.Queryable<FileConfig>().Where(c => c.Id == dto.Id).FirstAsync()
            ?? throw new ApiException("存储配置不存在");
        // config 内密钥子键留空/打码值时保持原值不覆盖（对齐 NestJS mergeConfigSecrets）
        var config = MergeConfigSecrets(dto.Config, exist.Config);
        await _db.Updateable<FileConfig>()
            .SetColumns(c => new FileConfig
            {
                Name = dto.Name, Storage = dto.Storage, Config = config,
                Master = dto.Master!, UpdateTime = TimeUtil.NowUtc,
            })
            .Where(c => c.Id == dto.Id).ExecuteCommandAsync();
    }

    // 设为主配置：清掉其他主标记，仅此一个为主（对齐 NestJS setMaster）
    public async Task SetMasterAsync(int id)
    {
        var exist = await _db.Queryable<FileConfig>().Where(c => c.Id == id).FirstAsync()
            ?? throw new ApiException("存储配置不存在");
        var now = TimeUtil.NowUtc;
        await _db.Updateable<FileConfig>()
            .SetColumns(c => new FileConfig { Master = "0", UpdateTime = now })
            .Where(c => c.Master == "1").ExecuteCommandAsync();
        await _db.Updateable<FileConfig>()
            .SetColumns(c => new FileConfig { Master = "1", UpdateTime = now })
            .Where(c => c.Id == id).ExecuteCommandAsync();
    }

    public async Task DeleteConfigAsync(List<int> idArr) =>
        await _db.Deleteable<FileConfig>().Where(c => idArr.Contains(c.Id)).ExecuteCommandAsync();

    // 分页查询存储配置（name 模糊，create_time 升序）
    public async Task<PageResult<FileConfig>> ConfigListAsync(ReqFileConfigList req)
    {
        RefAsync<int> total = 0;
        var rows = await _db.Queryable<FileConfig>()
            .WhereIF(!string.IsNullOrEmpty(req.Name), c => c.Name.Contains(req.Name!))
            .OrderBy(c => c.CreateTime, OrderByType.Asc)
            .ToPageListAsync(req.PageNum, req.PageSize, total);
        // 出参打码 config 内密钥子键(accessKey/secretKey/password)，endpoint/bucket 等仍可见（对齐 NestJS maskConfig）
        foreach (var row in rows) row.Config = MaskConfig(row.Config);
        return new PageResult<FileConfig>(rows, total);
    }

    // config 内密钥子键出参打码（不影响 endpoint/bucket/host 等可见字段，对齐 NestJS maskConfig）
    private static StorageConfig MaskConfig(StorageConfig config)
    {
        if (config == null) return config!;
        if (!string.IsNullOrEmpty(config.AccessKey)) config.AccessKey = "******";
        if (!string.IsNullOrEmpty(config.SecretKey)) config.SecretKey = "******";
        if (!string.IsNullOrEmpty(config.Password)) config.Password = "******";
        return config;
    }

    // 更新时 config 内密钥子键若留空/打码值，保持原值不覆盖（对齐 NestJS mergeConfigSecrets）
    private static StorageConfig MergeConfigSecrets(StorageConfig incoming, StorageConfig existing)
    {
        if (IsMaskedOrEmpty(incoming.AccessKey)) incoming.AccessKey = existing?.AccessKey;
        if (IsMaskedOrEmpty(incoming.SecretKey)) incoming.SecretKey = existing?.SecretKey;
        if (IsMaskedOrEmpty(incoming.Password)) incoming.Password = existing?.Password;
        return incoming;
    }

    // 打码或为空判定：留空或纯 * 串视为"不修改"（对齐 NestJS isMaskedOrEmpty）
    private static bool IsMaskedOrEmpty(string? value) => string.IsNullOrEmpty(value) || Regex.IsMatch(value, @"^\*+$");
}
