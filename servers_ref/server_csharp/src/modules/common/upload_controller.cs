using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Config;

namespace QAdmin.Modules.Common;

// 通用文件上传，字节级对齐 NestJS server/src/modules/common/upload。
// NestJS 用 multer diskStorage：文件落 <uploadPath>/<YYYY-MM-DD>/<uniqueSuffix>-<originalname>，
// 并把 req.query.fileName 改写为 /upload/<YYYY-MM-DD>/<uniqueSuffix>-<originalname>。
// C# 无 multer，在 controller 内复刻同一套存储 + 命名逻辑。
[ApiController]
[Route("common")]
public sealed class UploadController : ControllerBase
{
    // 单文件大小上限 20MB，对齐 NestJS UPLOAD_MAX_FILE_SIZE = 20 * 1024 * 1024
    private const long MaxFileSize = 20L * 1024 * 1024;
    // 数组上传最多 20 个，对齐 NestJS FilesInterceptor('files', 20)
    private const int MaxFiles = 20;

    // 扩展名白名单：图片 + 常见文档，显式挡 .html/.svg/.js/可执行（同源静态托管下可被利用做 XSS/钓鱼），对齐 NestJS uploadFileFilter
    private static readonly HashSet<string> AllowedExts = new(StringComparer.OrdinalIgnoreCase)
    {
        "jpg", "jpeg", "png", "gif", "webp", "bmp", "ico",
        "pdf", "doc", "docx", "xls", "xlsx", "ppt", "pptx", "csv", "txt", "zip",
    };

    private readonly AppConfig _cfg;

    public UploadController(AppConfig cfg) => _cfg = cfg;

    // 单文件上传：NestJS 直接 return 对象，AjaxResult.success 包到 data → { code, msg, data: { fileName, originalname, mimetype, size } }
    // 前端 FileUpload/ImageUpload 读 res.data.fileName，故 C# 须显式 { data = ... }（响应壳对对象是摊平、非包 data）
    [HttpPost("upload")]
    public async Task<object> UploadFile([FromForm(Name = "file")] IFormFile file)
    {
        Validate(file);
        var (fileName, _) = await SaveAsync(file);
        return new
        {
            data = new
            {
                fileName,
                originalname = file.FileName,
                mimetype = file.ContentType,
                size = file.Length,
            },
        };
    }

    // 多文件上传（最多 20 个）：NestJS 直接 return 数组，响应壳包到 { data: [...] }。
    // 每项 { fileName, originalname, mimetype, size }；返回 List 由 ResponseWrapFilter 自动包 data。
    [HttpPost("uploads")]
    public async Task<object> UploadFiles([FromForm(Name = "files")] List<IFormFile> files)
    {
        if (files.Count > MaxFiles) throw new ApiException($"最多上传 {MaxFiles} 个文件");
        var result = new List<object>();
        foreach (var file in files)
        {
            Validate(file);
            var (fileName, _) = await SaveAsync(file);
            result.Add(new
            {
                fileName,
                originalname = file.FileName,
                mimetype = file.ContentType,
                size = file.Length,
            });
        }
        return result;
    }

    // 扩展名白名单 + 大小校验，对齐 NestJS uploadFileFilter + multer limits.fileSize。
    // 扩展名取法逐字对齐 NestJS：lastIndexOf('.') >= 0 时取其后小写，否则空；空或非白名单一律拒绝。
    private static void Validate(IFormFile file)
    {
        var name = file.FileName ?? "";
        var dot = name.LastIndexOf('.');
        var ext = dot >= 0 ? name[(dot + 1)..].ToLowerInvariant() : "";
        if (!AllowedExts.Contains(ext))
            throw new ApiException($"不支持的上传文件类型: {(ext.Length > 0 ? "." + ext : "无扩展名")}");
        if (file.Length > MaxFileSize) throw new ApiException($"文件大小超过限制 ({MaxFileSize / 1024 / 1024}MB)");
    }

    // 落盘 + 生成 fileName/savedName，对齐 NestJS storage()：
    // 目录 <uploadPath>/<YYYY-MM-DD>（无配置则 public/upload/<date>）
    // 文件名 <Date.now()>-<round(random*1e9)>-<originalname>（无后缀时按 mimetype subtype 补后缀）
    // 返回 fileName=/upload/<date>/<savedName>
    private async Task<(string fileName, string savedName)> SaveAsync(IFormFile file)
    {
        var currentDate = DateTime.UtcNow.ToString(TimeUtil.DateFmt);
        var dir = string.IsNullOrEmpty(_cfg.App.UploadPath)
            ? Path.Combine(AppContext.BaseDirectory, "public", "upload", currentDate)
            : Path.Combine(_cfg.App.UploadPath, currentDate);
        Directory.CreateDirectory(dir);

        var rnd = global::System.Random.Shared.Next(0, 1_000_000_001);
        var uniqueSuffix = $"{DateTimeOffset.UtcNow.ToUnixTimeMilliseconds()}-{rnd}";
        var originalname = file.FileName;
        if (originalname.LastIndexOf('.') < 0)
        {
            // 无后缀时取 mimetype 的 subtype 拼接（whatwg-mimetype subtype 等价取 / 后一段）
            var mime = file.ContentType ?? "";
            var slash = mime.IndexOf('/');
            var subtype = slash >= 0 ? mime[(slash + 1)..] : mime;
            originalname = $"{originalname}.{subtype}";
        }
        var savedName = $"{uniqueSuffix}-{originalname}";

        await using var fs = global::System.IO.File.Create(Path.Combine(dir, savedName));
        await file.CopyToAsync(fs);

        var fileName = $"/upload/{currentDate}/{savedName}";
        return (fileName, savedName);
    }
}
