namespace QAdmin.Modules.Monitor;

// 数据库表数据分页查询（对齐 NestJS ReqMonTableDataDto extends PaginationDto）
public sealed class ReqMonTableDataDto
{
    public int PageNum { get; set; } = 1;
    public int PageSize { get; set; }
    public string? OrderByColumn { get; set; }
    public string? IsAsc { get; set; }
    public string? FilterColumn { get; set; }
    public string? FilterValue { get; set; }
    public string? FilterMode { get; set; } // like | exact，默认 like

    // take=pageSize（未传则默认 1000，对齐 NestJS LIMIT），skip=(pageNum-1)*pageSize
    public int Take => PageSize > 0 ? PageSize : 1000;
    public int Skip => PageSize > 0 ? (Math.Max(PageNum, 1) - 1) * PageSize : 0;
}
