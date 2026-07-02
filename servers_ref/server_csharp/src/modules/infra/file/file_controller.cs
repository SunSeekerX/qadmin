using Microsoft.AspNetCore.Mvc;
using QAdmin.Common;
using QAdmin.Middleware;

namespace QAdmin.Modules.Infra;

// 文件管理（对齐 NestJS FileController，@Controller('infra/file')）
[ApiController]
[Route("infra/file")]
public sealed class FileController : ControllerBase
{
    private const long UploadMaxFileSize = 20L * 1024 * 1024;
    private static readonly HashSet<string> AllowedExts = new(StringComparer.OrdinalIgnoreCase)
    {
        "jpg", "jpeg", "png", "gif", "webp", "bmp", "ico",
        "pdf", "doc", "docx", "xls", "xlsx", "ppt", "pptx", "csv", "txt", "zip",
    };

    private readonly FileService _svc;
    public FileController(FileService svc) => _svc = svc;

    // 上传文件（对齐 NestJS @RequiresPermissions('infra:file:add')）
    [HttpPost("upload")]
    [RequiresPermissions("infra:file:add")]
    public async Task<object> Upload([FromForm] IFormFile file)
    {
        if (file == null) throw new ApiException("未接收到上传文件");
        ValidateUpload(file);
        using var ms = new MemoryStream();
        await file.CopyToAsync(ms);
        var record = await _svc.UploadAsync(file.FileName, ms.ToArray(), file.ContentType, (int)file.Length);
        return new { data = new { id = record.Id, name = record.Name, url = record.Url, size = record.Size } };
    }

    // 下载文件（对齐 NestJS @RequiresPermissions('infra:file:query') + 原始返回）
    [HttpGet("download/{id}")]
    [RequiresPermissions("infra:file:query")]
    [Keep]
    public async Task<IActionResult> Download(int id)
    {
        var (record, content) = await _svc.GetContentAsync(id);
        var contentType = string.IsNullOrEmpty(record.Type) ? "application/octet-stream" : record.Type;
        // 对齐 NestJS：attachment; filename="${encodeURIComponent(name)}"
        Response.Headers["Content-Disposition"] = $"attachment; filename=\"{Uri.EscapeDataString(record.Name)}\"";
        return File(content, contentType);
    }

    // ========== 存储配置（须在文件通用路由前声明，避免段冲突误判） ==========

    [HttpGet("config/list")]
    [RequiresPermissions("infra:file-config:query")]
    public async Task<object> ConfigList([FromQuery] ReqFileConfigList req) => await _svc.ConfigListAsync(req);

    [HttpPost("config")]
    [RequiresPermissions("infra:file-config:add")]
    [Log("文件存储配置", BusinessType.Insert)]
    public async Task<object?> AddConfig([FromBody] ReqAddFileConfig dto) { await _svc.AddConfigAsync(dto); return null; }

    [HttpPut("config")]
    [RequiresPermissions("infra:file-config:edit")]
    [Log("文件存储配置", BusinessType.Update)]
    public async Task<object?> UpdateConfig([FromBody] ReqUpdateFileConfig dto) { await _svc.UpdateConfigAsync(dto); return null; }

    [HttpPut("config/{id}/master")]
    [RequiresPermissions("infra:file-config:edit")]
    public async Task<object?> SetMaster(int id) { await _svc.SetMasterAsync(id); return null; }

    [HttpDelete("config/{ids}")]
    [RequiresPermissions("infra:file-config:remove")]
    public async Task<object?> DeleteConfig(string ids)
    {
        var idArr = ids.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToList();
        await _svc.DeleteConfigAsync(idArr);
        return null;
    }

    // ========== 文件 ==========

    [HttpGet("list")]
    [RequiresPermissions("infra:file:query")]
    public async Task<object> List([FromQuery] ReqFileList req) => await _svc.FileListAsync(req);

    [HttpDelete("{ids}")]
    [RequiresPermissions("infra:file:remove")]
    [Log("文件", BusinessType.Delete)]
    public async Task<object?> Delete(string ids)
    {
        var idArr = ids.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToList();
        await _svc.DeleteFileAsync(idArr);
        return null;
    }

    private static void ValidateUpload(IFormFile file)
    {
        var name = file.FileName ?? "";
        var dot = name.LastIndexOf('.');
        var ext = dot >= 0 ? name[(dot + 1)..].ToLowerInvariant() : "";
        if (!AllowedExts.Contains(ext))
            throw new ApiException($"不支持的上传文件类型: {(ext.Length > 0 ? "." + ext : "无扩展名")}");
        if (file.Length > UploadMaxFileSize) throw new ApiException($"文件大小超过限制 ({UploadMaxFileSize / 1024 / 1024}MB)");
    }
}
