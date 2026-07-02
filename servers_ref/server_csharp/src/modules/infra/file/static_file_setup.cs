using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.FileProviders;
using QAdmin.Config;

namespace QAdmin.Modules.Infra;

// 上传目录静态访问接线（对齐 NestJS main.ts：app.useStaticAssets(uploadPath, { prefix: '/upload' })）
// 静态中间件在路由/鉴权之外，免鉴权，URL 不带 /api-cs 全局前缀。
// 主程序需在 Program.cs 的 app.UseRouting() 之前调用：app.UseUploadStaticFiles();
public static class StaticFileSetup
{
    public static void UseUploadStaticFiles(this WebApplication app)
    {
        var cfg = app.Services.GetRequiredService<AppConfig>();
        // 回退路径必须与 UploadController 一致：UploadPath 为空时落 BaseDirectory/public/upload，
        // 否则上传成功但 /upload/... 静态访问 404。
        var root = string.IsNullOrEmpty(cfg.App.UploadPath)
            ? Path.Combine(AppContext.BaseDirectory, "public", "upload")
            : Path.GetFullPath(cfg.App.UploadPath);
        Directory.CreateDirectory(root);
        app.UseStaticFiles(new StaticFileOptions
        {
            FileProvider = new PhysicalFileProvider(root),
            RequestPath = "/upload",
        });
    }
}
