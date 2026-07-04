using Amazon.S3;
using Amazon.S3.Model;
using Amazon;
using FluentFTP;
using Renci.SshNet;

using QAdmin.Common;
using QAdmin.Entities;

namespace QAdmin.Modules.Infra;

// 文件存储抽象，对齐 NestJS storage/file_storage.ts（等价芋道 FileClient）
// local：本地磁盘；s3：S3 兼容（AWS S3 / MinIO / 阿里云 OSS / 腾讯云 COS / 七牛 等 S3 网关）；
// ftp / sftp：远程文件服务器
// 注：接入 ftp 时须按 config 的 allowSeparateTransferHost 控制 PASV 数据连接主机（默认拒绝 separate host 防 FTP bounce/SSRF，仅显式 true 放开，对齐 NestJS basic-ftp v6）
public interface IFileStorage
{
    Task<string> UploadAsync(string storagePath, byte[] content, string mime);
    Task DeleteAsync(string storagePath);
    Task<byte[]> GetContentAsync(string storagePath);
}

// 拼接远程路径：basePath + storagePath（POSIX 风格）
internal static class StoragePathUtil
{
    public static string JoinPosix(string? basePath, string storagePath)
    {
        var baseDir = (basePath ?? "").TrimEnd('/');
        var rel = storagePath.TrimStart('/');
        return string.IsNullOrEmpty(baseDir) ? rel : $"{baseDir}/{rel}";
    }

    public static string BuildUrl(StorageConfig config, string storagePath) =>
        $"{(config.Domain ?? "").TrimEnd('/')}/{storagePath}";
}

// 本地磁盘存储。basePath 优先取 config.BasePath（来自 DB JSON 列，系统边界可空兜底），
// 缺省回退 AppConfig.App.UploadPath（任务约定本地落盘根目录）
public sealed class LocalStorage : IFileStorage
{
    private readonly StorageConfig _config;
    private readonly string _root;

    public LocalStorage(StorageConfig config, string uploadPath)
    {
        _config = config;
        _root = string.IsNullOrEmpty(config.BasePath) ? uploadPath : config.BasePath;
    }

    public async Task<string> UploadAsync(string storagePath, byte[] content, string mime)
    {
        var full = Path.Combine(_root, storagePath);
        Directory.CreateDirectory(Path.GetDirectoryName(full)!);
        await File.WriteAllBytesAsync(full, content);
        // 对齐 NestJS：`${domain}/${storagePath}`，反斜杠转正斜杠
        return $"{_config.Domain ?? ""}/{storagePath}".Replace("\\", "/");
    }

    public Task DeleteAsync(string storagePath)
    {
        // 对齐 NestJS：删除失败仅打印堆栈，不抛
        try { File.Delete(Path.Combine(_root, storagePath)); }
        catch (Exception e) { Serilog.Log.ForContext<LocalStorage>().Warning(e, "文件删除失败"); }
        return Task.CompletedTask;
    }

    public Task<byte[]> GetContentAsync(string storagePath) =>
        File.ReadAllBytesAsync(Path.Combine(_root, storagePath));
}

// S3 存储（AWS S3 / MinIO / 兼容网关）。
public sealed class S3Storage : IFileStorage
{
    private readonly StorageConfig _config;
    private readonly IAmazonS3 _client;

    public S3Storage(StorageConfig config)
    {
        _config = config;
        _client = BuildClient(config);
    }

    public async Task<string> UploadAsync(string storagePath, byte[] content, string mime)
    {
        await _client.PutObjectAsync(new PutObjectRequest
        {
            BucketName = Require(_config.Bucket, "bucket"),
            Key = storagePath,
            InputStream = new MemoryStream(content, writable: false),
            ContentType = mime,
            AutoCloseStream = true,
        });
        var baseUrl = string.IsNullOrEmpty(_config.Domain)
            ? $"{Require(_config.Endpoint, "endpoint").TrimEnd('/')}/{Require(_config.Bucket, "bucket")}"
            : _config.Domain!.TrimEnd('/');
        return $"{baseUrl}/{storagePath}";
    }

    public async Task DeleteAsync(string storagePath)
    {
        await _client.DeleteObjectAsync(new DeleteObjectRequest
        {
            BucketName = Require(_config.Bucket, "bucket"),
            Key = storagePath,
        });
    }

    public async Task<byte[]> GetContentAsync(string storagePath)
    {
        using var res = await _client.GetObjectAsync(new GetObjectRequest
        {
            BucketName = Require(_config.Bucket, "bucket"),
            Key = storagePath,
        });
        await using var ms = new MemoryStream();
        await res.ResponseStream.CopyToAsync(ms);
        return ms.ToArray();
    }

    private static IAmazonS3 BuildClient(StorageConfig config)
    {
        var endpoint = Require(config.Endpoint, "endpoint");
        var accessKey = Require(config.AccessKey, "accessKey");
        var secretKey = Require(config.SecretKey, "secretKey");
        var region = string.IsNullOrEmpty(config.Region) ? "us-east-1" : config.Region;
        var s3cfg = new AmazonS3Config
        {
            RegionEndpoint = RegionEndpoint.GetBySystemName(region),
            ServiceURL = endpoint,
            ForcePathStyle = true,
        };
        return new AmazonS3Client(accessKey, secretKey, s3cfg);
    }

    private static string Require(string? value, string name) =>
        !string.IsNullOrEmpty(value) ? value : throw new ApiException($"S3 存储缺少配置: {name}");
}

// FTP 存储。每次操作独立连接，避免共享状态。
public sealed class FtpStorage : IFileStorage
{
    private readonly StorageConfig _config;

    public FtpStorage(StorageConfig config) => _config = config;

    public Task<string> UploadAsync(string storagePath, byte[] content, string mime) =>
        RunAsync(async client =>
        {
            var remote = StoragePathUtil.JoinPosix(_config.BasePath, storagePath);
            client.Config.Navigate = FtpNavigate.Auto;
            await client.CreateDirectory(Path.GetDirectoryName(remote)?.Replace("\\", "/") ?? "/");
            await client.UploadBytes(content, remote, FtpRemoteExists.Overwrite, false);
            return StoragePathUtil.BuildUrl(_config, storagePath);
        });

    public Task DeleteAsync(string storagePath) =>
        RunAsync(async client =>
        {
            var remote = StoragePathUtil.JoinPosix(_config.BasePath, storagePath);
            if (await client.FileExists(remote)) await client.DeleteFile(remote);
            return 0;
        });

    public Task<byte[]> GetContentAsync(string storagePath) =>
        RunAsync(client => client.DownloadBytes(StoragePathUtil.JoinPosix(_config.BasePath, storagePath), CancellationToken.None));

    private async Task<T> RunAsync<T>(Func<AsyncFtpClient, Task<T>> fn)
    {
        var host = Require(_config.Host, "host");
        var user = Require(_config.Username, "username");
        var password = Require(_config.Password, "password");
        var port = _config.Port is > 0 ? _config.Port.Value : 21;
        var client = new AsyncFtpClient(host, user, password, port);
        client.Config.DataConnectionType = _config.AllowSeparateTransferHost == true
            ? FtpDataConnectionType.AutoPassive
            : FtpDataConnectionType.PASV;
        client.Config.ValidateAnyCertificate = true; // 与 NestJS 未做 TLS 校验等价；FTP 本身 secure=false
        await client.Connect();
        try { return await fn(client); }
        finally
        {
            if (client.IsConnected) await client.Disconnect();
            client.Dispose();
        }
    }

    private static string Require(string? value, string name) =>
        !string.IsNullOrEmpty(value) ? value : throw new ApiException($"FTP 存储缺少配置: {name}");
}

// SFTP 存储（SSH.NET）。
public sealed class SftpStorage : IFileStorage
{
    private readonly StorageConfig _config;

    public SftpStorage(StorageConfig config) => _config = config;

    public Task<string> UploadAsync(string storagePath, byte[] content, string mime)
    {
        var remote = StoragePathUtil.JoinPosix(_config.BasePath, storagePath);
        return RunAsync(client =>
        {
            EnsureDirectory(client, Path.GetDirectoryName(remote)?.Replace("\\", "/"));
            using var ms = new MemoryStream(content, writable: false);
            client.UploadFile(ms, remote, true);
            return StoragePathUtil.BuildUrl(_config, storagePath);
        });
    }

    public Task DeleteAsync(string storagePath)
    {
        var remote = StoragePathUtil.JoinPosix(_config.BasePath, storagePath);
        return RunAsync(client =>
        {
            client.DeleteFile(remote);
            return 0;
        });
    }

    public Task<byte[]> GetContentAsync(string storagePath)
    {
        var remote = StoragePathUtil.JoinPosix(_config.BasePath, storagePath);
        return RunAsync(client =>
        {
            using var ms = new MemoryStream();
            client.DownloadFile(remote, ms);
            return ms.ToArray();
        });
    }

    private Task<T> RunAsync<T>(Func<SftpClient, T> fn)
    {
        var host = Require(_config.Host, "host");
        var user = Require(_config.Username, "username");
        var password = Require(_config.Password, "password");
        var port = _config.Port is > 0 ? _config.Port.Value : 22;
        using var client = new SftpClient(host, port, user, password);
        client.Connect();
        try { return Task.FromResult(fn(client)); }
        finally
        {
            if (client.IsConnected) client.Disconnect();
        }
    }

    private static void EnsureDirectory(SftpClient client, string? dir)
    {
        if (string.IsNullOrEmpty(dir) || dir == "/") return;
        var parts = dir.Split('/', StringSplitOptions.RemoveEmptyEntries);
        var current = dir.StartsWith('/') ? "/" : "";
        foreach (var part in parts)
        {
            current = current == "/" ? "/" + part : (string.IsNullOrEmpty(current) ? part : current + "/" + part);
            if (!client.Exists(current)) client.CreateDirectory(current);
        }
    }

    private static string Require(string? value, string name) =>
        !string.IsNullOrEmpty(value) ? value : throw new ApiException($"SFTP 存储缺少配置: {name}");
}

// 按存储类型创建策略实例（对齐 NestJS createStorage：默认 local）
public static class StorageFactory
{
    public static IFileStorage Create(string storage, StorageConfig config, string uploadPath)
    {
        return storage switch
        {
            "s3" => new S3Storage(config),
            "ftp" => new FtpStorage(config),
            "sftp" => new SftpStorage(config),
            _ => new LocalStorage(config, uploadPath),
        };
    }
}
