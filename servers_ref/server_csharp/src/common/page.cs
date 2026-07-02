namespace QAdmin.Common;

// 标记接口：实现者整体包进 data，不被 ResponseWrapFilter 摊平到信封顶层
public interface IWrapInData { }

// 分页响应：序列化后为 { code, msg, data: { rows, total } }（对齐 NestJS AjaxResult / Go OkPage，前端读 response.data.rows）
public sealed class PageResult<T> : IWrapInData
{
    public List<T> Rows { get; set; } = new();
    public long Total { get; set; }

    public PageResult() { }

    public PageResult(List<T> rows, long total)
    {
        Rows = rows;
        Total = total;
    }
}

// 列表响应（非分页）：{ code, msg, data: { list, total } }
public sealed class ListResult<T> : IWrapInData
{
    public List<T> List { get; set; } = new();
    public long Total { get; set; }

    public ListResult(List<T> list, long total)
    {
        List = list;
        Total = total;
    }
}

// 分页查询基类：pageNum/pageSize（前端传入）+ 排序
public class PageQuery
{
    public int PageNum { get; set; } = 1;
    public int PageSize { get; set; } = 10;
    public string? OrderByColumn { get; set; }
    public string? IsAsc { get; set; }

    public int Offset => (PageNum < 1 ? 0 : PageNum - 1) * (PageSize < 1 ? 10 : PageSize);
    public int Limit => PageSize < 1 ? 10 : PageSize;
}
