namespace QAdmin.Modules.Monitor;

// ClickHouse 表数据分页查询（对齐 NestJS ReqChTableDataDto extends PaginationDto）
public sealed class ChTableDataQuery
{
    public int PageNum { get; set; } = 1;
    public int PageSize { get; set; }
    public string? OrderByColumn { get; set; }
    public string? IsAsc { get; set; }
    public string? FilterColumn { get; set; }
    public string? FilterValue { get; set; }
    public string? FilterMode { get; set; } // like | exact

    // take=pageSize（未传则默认 500，对齐 NestJS LIMIT），skip=(pageNum-1)*pageSize
    public int Take => PageSize > 0 ? PageSize : 500;
    public int Skip => PageSize > 0 ? (Math.Max(PageNum, 1) - 1) * PageSize : 0;
}
