using Microsoft.AspNetCore.Mvc;
using MiniExcelLibs;
using SqlSugar;
using System.Data;
using QAdmin.Common;
using QAdmin.Config;
using QAdmin.Middleware;

namespace QAdmin.Modules.System;

[ApiController]
[Route("system/user")]
public sealed class UserController : ControllerBase
{
    private const long ImportMaxFileSize = 20L * 1024 * 1024;
    private static readonly HashSet<string> ImportExts = new(StringComparer.OrdinalIgnoreCase) { "xlsx", "xls", "csv" };
    private static readonly string[] ImportColumns = ["userName", "nickName", "phonenumber", "password", "status"];
    private static readonly string[] ImportLabels = ["用户账号", "用户昵称", "手机号码", "密码", "帐号状态"];

    private readonly UserService _svc;
    private readonly PostService _postSvc;
    private readonly ISqlSugarClient _db;
    private readonly AppConfig _cfg;

    public UserController(UserService svc, PostService postSvc, ISqlSugarClient db, AppConfig cfg)
    {
        _svc = svc; _postSvc = postSvc; _db = db; _cfg = cfg;
    }

    [HttpGet("list")]
    [DataScope(userAlias: "user")]
    [RequiresPermissions("system:user:query")]
    public async Task<object> List([FromQuery] ReqUserList req)
        => await _svc.ListAsync(req, DataScopeContext.Get(HttpContext));

    [HttpGet("")]
    [RequiresPermissions("system:user:add", "system:user:edit")]
    public async Task<object> GetPostAndRole()
        => new { data = new { posts = await _postSvc.ListAllAsync(), roles = await _svc.ListAllRolesAsync() } };

    [HttpGet("profile")]
    public async Task<object> Profile()
    {
        var user = await _svc.LoadUserWithRelationsAsync((int)HttpContext.UserId());
        var postGroup = string.Join("、", (user?.Posts ?? new()).Select(p => p.PostName));
        var roleGroup = string.Join("、", (user?.Roles ?? new()).Select(r => r.RoleName));
        return new { data = new { user, postGroup, roleGroup } };
    }

    [HttpPut("profile")]
    [RepeatSubmit]
    [Log("用户管理", BusinessType.Update)]
    public async Task<object?> UpdateProfile([FromBody] Dictionary<string, object?> patch)
    {
        await _svc.UpdateProfileAsync((int)HttpContext.UserId(), patch);
        return null;
    }

    [HttpPut("profile/updatePwd")]
    [RepeatSubmit]
    [Log("用户管理", BusinessType.Update)]
    public async Task<object?> UpdateSelfPwd([FromBody] ReqUpdateSelfPwd req)
    {
        await _svc.UpdateSelfPwdAsync((int)HttpContext.UserId(), req.OldPassword, req.NewPassword);
        return null;
    }

    [HttpGet("pref/pagination")]
    public async Task<object> PaginationPref()
    {
        var cfg = await _db.Queryable<Entities.SysConfig>()
            .Where(c => c.ConfigKey == "pagination_page_sizes_admin").Select(c => c.ConfigValue).FirstAsync();
        // 对齐 NestJS：{ pageSizes, pagination } 整体进 data（外层 { data = ... } 经 wrap 摊为 {code,msg,data:{...}}）
        return new
        {
            data = new
            {
                pageSizes = UserService.ParsePageSizes(cfg),
                pagination = await _svc.GetPaginationAsync((int)HttpContext.UserId()),
            },
        };
    }

    [HttpPut("pref/pagination")]
    public async Task<object?> UpdatePaginationPref([FromBody] ReqUpdatePaginationPref req)
    {
        await _svc.SetPaginationAsync((int)HttpContext.UserId(), req.Key, req.Size);
        return null;
    }

    [HttpGet("authRole/{userId}")]
    [RequiresPermissions("system:user:edit")]
    public async Task<object> AuthRole(int userId) => new { data = await _svc.AuthRoleAsync(userId) };

    [HttpPut("authRole")]
    [RequiresPermissions("system:user:edit")]
    [RepeatSubmit]
    public async Task<object?> UpdateAuthRole([FromQuery] int userId, [FromQuery] string roleIds)
    {
        var ids = roleIds.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToList();
        await _svc.UpdateAuthRoleAsync(userId, ids, HttpContext.UserName());
        return null;
    }

    [HttpGet("{userId}")]
    [DataScope(userAlias: "user")]
    [RequiresPermissions("system:user:query")]
    public async Task<object> One(int userId)
    {
        var user = await _svc.LoadUserWithRelationsAsync(userId, DataScopeContext.Get(HttpContext))
            ?? throw BizErrors.BizError("NOT_FOUND");
        var postIds = (user?.Posts ?? new()).Select(p => p.PostId).ToList();
        var roleIds = (user?.Roles ?? new()).Select(r => r.RoleId).ToList();
        return new
        {
            data = new
            {
                user,
                postIds,
                roleIds,
                posts = await _postSvc.ListAllAsync(),
                roles = await _svc.ListAllRolesAsync(),
            },
        };
    }

    [HttpPost("")]
    [RequiresPermissions("system:user:add")]
    [RepeatSubmit]
    [Log("用户管理", BusinessType.Insert)]
    public async Task<object?> Add([FromBody] ReqAddUser req)
    {
        await _svc.AddUserAsync(req, HttpContext.UserName());
        return null;
    }

    [HttpPut("")]
    [RequiresPermissions("system:user:edit")]
    [RepeatSubmit]
    [Log("用户管理", BusinessType.Update)]
    public async Task<object?> Update([FromBody] ReqUpdateUser req)
    {
        await _svc.UpdateUserAsync(req, HttpContext.UserName());
        return null;
    }

    [HttpDelete("{userIds}")]
    [RequiresPermissions("system:user:remove")]
    [Log("用户管理", BusinessType.Delete)]
    public async Task<object?> Delete(string userIds)
    {
        var ids = userIds.Split(',', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse).ToList();
        await _svc.DeleteAsync(ids, HttpContext.UserName());
        return null;
    }

    [HttpPut("resetPwd")]
    [RequiresPermissions("system:user:resetPwd")]
    [RepeatSubmit]
    [Log("用户管理", BusinessType.Update)]
    public async Task<object?> ResetPwd([FromBody] ReqResetPwd req)
    {
        await _svc.ResetPwdAsync(req.UserId, req.Password, HttpContext.UserName());
        return null;
    }

    [HttpPut("changeStatus")]
    [RequiresPermissions("system:user:edit")]
    [RepeatSubmit]
    [Log("用户管理", BusinessType.Update)]
    public async Task<object?> ChangeStatus([FromBody] ReqChangeStatus req)
    {
        await _svc.ChangeStatusAsync(req.UserId, req.Status, HttpContext.UserName());
        return null;
    }

    [HttpPost("profile/avatar")]
    [RepeatSubmit]
    public async Task<object> Avatar([FromForm(Name = "avatarfile")] IFormFile? avatarfile, [FromQuery] string? fileName)
    {
        // 保存上传文件到 UploadPath，头像值用 fileName（对齐 NestJS：前端先算好 fileName）
        var name = fileName ?? $"{Guid.NewGuid():N}{Path.GetExtension(avatarfile?.FileName)}";
        if (avatarfile != null)
        {
            var dir = Path.Combine(_cfg.App.UploadPath, DateTime.UtcNow.ToString("yyyyMMdd"));
            Directory.CreateDirectory(dir);
            await using var fs = global::System.IO.File.Create(Path.Combine(dir, Path.GetFileName(name)));
            await avatarfile.CopyToAsync(fs);
        }
        await _svc.UpdateProfileAsync((int)HttpContext.UserId(), new Dictionary<string, object?> { ["avatar"] = name });
        return new { data = new { imgUrl = name } };
    }

    [HttpPost("export")]
    [DataScope(userAlias: "user")]
    [RequiresPermissions("system:user:export")]
    [RepeatSubmit]
    [Keep]
    [Log("用户管理", BusinessType.Export, SaveResponse = false)]
    public async Task<IActionResult> Export([FromBody] ReqUserList req)
    {
        req.PageSize = 100000;
        var page = await _svc.ListAsync(req, DataScopeContext.Get(HttpContext));
        var stream = new MemoryStream();
        await stream.SaveAsAsync(page.Rows);
        return File(stream.ToArray(), "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet", "user.xlsx");
    }

    [HttpPost("importTemplate")]
    [RequiresPermissions("system:user:import")]
    [RepeatSubmit]
    [Keep]
    public async Task<IActionResult> ImportTemplate()
    {
        var stream = new MemoryStream();
        var table = new DataTable();
        for (var i = 0; i < ImportColumns.Length; i++) table.Columns.Add(((char)('A' + i)).ToString());
        table.Rows.Add(ImportColumns.Cast<object>().ToArray());
        table.Rows.Add(ImportLabels.Cast<object>().ToArray());
        await stream.SaveAsAsync(table, printHeader: false);
        return File(stream.ToArray(), "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet", "user_template.xlsx");
    }

    [HttpPost("importData")]
    [RequiresPermissions("system:user:import")]
    [RepeatSubmit]
    public async Task<object> ImportData([FromForm] IFormFile file)
    {
        ValidateImportFile(file);
        List<ImportUserRow> dataRows;
        try
        {
            await using var s = file.OpenReadStream();
            var rows = s.Query()
                .Select(row => row as IDictionary<string, object>)
                .Where(row => row != null)
                .ToList()!;
            if (rows.Count < 2 || !HeaderMatches(rows[0]!))
                throw new ApiException("文件格式错误");
            dataRows = rows.Skip(2)
                .Select(row => new ImportUserRow
                {
                    UserName = GetCell(row!, ColumnName(0)),
                    NickName = GetCell(row!, ColumnName(1)),
                    Phonenumber = GetCell(row!, ColumnName(2)),
                    Password = GetCell(row!, ColumnName(3)),
                    Status = GetCell(row!, ColumnName(4)),
                })
                .ToList();
        }
        catch (ApiException) { throw; }
        catch (Exception) { throw new ApiException("文件格式错误"); }
        var count = await _svc.ImportUsersAsync(dataRows, HttpContext.UserName());
        return new { msg = $"成功导入 {count} 条" };
    }

    private static void ValidateImportFile(IFormFile? file)
    {
        if (file == null) throw new ApiException("未接收到上传文件");
        var name = file?.FileName ?? "";
        var dot = name.LastIndexOf('.');
        var ext = dot >= 0 ? name[(dot + 1)..].ToLowerInvariant() : "";
        if (!ImportExts.Contains(ext))
            throw new ApiException($"不支持的上传文件类型: {(ext.Length > 0 ? "." + ext : "无扩展名")}");
        if (file.Length > ImportMaxFileSize) throw new ApiException($"文件大小超过限制 ({ImportMaxFileSize / 1024 / 1024}MB)");
    }

    private static string? GetCell(dynamic row, string key)
    {
        if (row is IDictionary<string, object> dict && dict.TryGetValue(key, out var value))
            return value?.ToString();
        return null;
    }

    private static string ColumnName(int index) => ((char)('A' + index)).ToString();

    private static bool HeaderMatches(IDictionary<string, object> row)
    {
        if (!ImportColumns.SequenceEqual(ImportColumns.Select((_, index) => GetCell(row, ColumnName(index))))) return false;
        foreach (var cell in row)
        {
            if (cell.Key.Length == 1 && cell.Key[0] > 'A' + ImportColumns.Length - 1 && !string.IsNullOrEmpty(cell.Value?.ToString()))
                return false;
        }
        return true;
    }
}
