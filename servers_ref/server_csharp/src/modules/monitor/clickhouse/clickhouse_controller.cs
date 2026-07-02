using Microsoft.AspNetCore.Mvc;
using QAdmin.Middleware;

namespace QAdmin.Modules.Monitor;

// ClickHouse 管理（监控子域），对齐 NestJS monitor/clickhouse 控制器 9 端点。
// 权限：list 端点 monitor:clickhouse:list；execute-ddl 端点 monitor:clickhouse:ddl。
// CH 不可用时 service 抛 ClickHouseUnavailableException → GlobalExceptionFilter 映射 HTTP 503（不阻塞、不崩）。
[ApiController]
[Route("monitor/clickhouse")]
public sealed class ClickHouseController : ControllerBase
{
    private readonly ClickHouseService _svc;
    public ClickHouseController(ClickHouseService svc) => _svc = svc;

    [HttpGet("tables")]
    [RequiresPermissions("monitor:clickhouse:list")]
    public async Task<object> GetTables() => new { data = await _svc.GetTablesAsync() };

    [HttpGet("columns/{tableName}")]
    [RequiresPermissions("monitor:clickhouse:list")]
    public async Task<object> GetColumns(string tableName) => new { data = await _svc.GetColumnsAsync(tableName) };

    [HttpGet("data/{tableName}")]
    [RequiresPermissions("monitor:clickhouse:list")]
    public async Task<object> GetTableData(string tableName, [FromQuery] ChTableDataQuery dto)
        => new { data = await _svc.GetTableDataAsync(tableName, dto) };

    [HttpGet("create-sql/{tableName}")]
    [RequiresPermissions("monitor:clickhouse:list")]
    public async Task<object> GetCreateSql(string tableName) => new { data = await _svc.GetCreateSqlAsync(tableName) };

    [HttpGet("ddl-content")]
    [RequiresPermissions("monitor:clickhouse:list")]
    public object GetDdlContent() => new { data = _svc.GetDdlContent() };

    [HttpGet("schema-snapshot")]
    [RequiresPermissions("monitor:clickhouse:list")]
    public async Task<object> GetSchemaSnapshot() => new { data = await _svc.GetSchemaSnapshotAsync() };

    [HttpGet("schema-diff")]
    [RequiresPermissions("monitor:clickhouse:list")]
    public async Task<object> GetSchemaDiff() => new { data = await _svc.GetSchemaDiffAsync() };

    [HttpPost("execute-ddl")]
    [RequiresPermissions("monitor:clickhouse:ddl")]
    public async Task<object> ExecuteDdl() => new { data = await _svc.ExecuteDdlAsync() };
}
