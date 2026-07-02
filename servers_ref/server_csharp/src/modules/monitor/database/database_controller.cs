using Microsoft.AspNetCore.Mvc;
using QAdmin.Middleware;

namespace QAdmin.Modules.Monitor;

[ApiController]
[Route("monitor/database")]
public sealed class DatabaseController : ControllerBase
{
    private readonly DatabaseService _svc;
    public DatabaseController(DatabaseService svc) => _svc = svc;

    [HttpGet("tables")]
    [RequiresPermissions("monitor:resource:list")]
    public async Task<object> Tables() => new { data = await _svc.TablesAsync() };

    [HttpGet("size")]
    [RequiresPermissions("monitor:resource:list")]
    public async Task<object> Size() => new { data = await _svc.SizeAsync() };

    [HttpGet("columns/{tableName}")]
    [RequiresPermissions("monitor:resource:list")]
    public async Task<object> Columns(string tableName) => new { data = await _svc.ColumnsAsync(tableName) };

    [HttpGet("indexes/{tableName}")]
    [RequiresPermissions("monitor:resource:list")]
    public async Task<object> Indexes(string tableName) => new { data = await _svc.IndexesAsync(tableName) };

    [HttpGet("data/{tableName}")]
    [RequiresPermissions("monitor:resource:list")]
    public async Task<object> Data(string tableName, [FromQuery] ReqMonTableDataDto dto)
        => new { data = await _svc.DataAsync(tableName, dto) };

    [HttpGet("create-sql/{tableName}")]
    [RequiresPermissions("monitor:resource:list")]
    public async Task<object> CreateSql(string tableName) => new { data = await _svc.CreateSqlAsync(tableName) };
}
