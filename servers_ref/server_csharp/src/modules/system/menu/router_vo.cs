using System.Text.Json.Serialization;
using QAdmin.Entities;

namespace QAdmin.Modules.System;

public sealed class RouterMeta
{
    public string Title { get; set; } = "";
    public string Icon { get; set; } = "";
    public bool NoCache { get; set; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? Link { get; set; }
}

public sealed class RouterVo
{
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? Name { get; set; }
    public string Path { get; set; } = "";
    public bool Hidden { get; set; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? Redirect { get; set; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? Component { get; set; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public bool? AlwaysShow { get; set; }
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public string? Query { get; set; }
    public RouterMeta Meta { get; set; } = new();
    [JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)]
    public List<RouterVo>? Children { get; set; }
}

// 扁平菜单 → 前端路由树（纯函数，字节级复刻 NestJS getMenuList + createRouterTree）
public static class RouterBuilder
{
    public static List<RouterVo> Build(List<SysMenu> menus)
    {
        var byParent = menus.GroupBy(m => m.ParentId ?? 0).ToDictionary(g => g.Key, g => g.OrderBy(m => m.OrderNum).ToList());
        var roots = byParent.TryGetValue(0, out var r) ? r : new List<SysMenu>();

        var result = new List<RouterVo>();
        foreach (var node in roots)
        {
            if (node.MenuType == "C")
            {
                // 顶级 C：包一层 Layout 壳（壳本身也过 createRouter），真实页面作为唯一子节点(保留原始相对路径)
                result.Add(new RouterVo
                {
                    Name = null,
                    Path = "/",
                    Hidden = false,         // visible '0' → 不隐藏
                    Component = "Layout",   // 壳 menuType 非 M → component = 壳的 component
                    Meta = new RouterMeta { Title = "", Icon = "", NoCache = true, Link = null },
                    Children = new List<RouterVo> { CreateRouter(node, byParent, node.Path ?? "") },
                });
            }
            else
            {
                // 顶级 M：path 先变 '/'+path，再过 createRouter（component 判定会看到 '/'）
                result.Add(CreateRouter(node, byParent, "/" + (node.Path ?? "")));
            }
        }
        return result;
    }

    private static RouterVo CreateRouter(SysMenu node, Dictionary<int, List<SysMenu>> byParent, string effPath)
    {
        var vo = new RouterVo
        {
            Name = FirstToUpper(effPath),
            Path = effPath,
            Hidden = node.Visible != "0",   // visible=='0'?false:true
            Meta = new RouterMeta
            {
                Title = node.MenuName,
                Icon = node.Icon,
                NoCache = node.IsCache != "0", // isCache==0?false:true
                Link = node.IsFrame == 0 ? node.Component : null,
            },
        };

        if (node.MenuType == "M" && node.IsFrame == 1) vo.Redirect = "noRedirect";
        if (node.MenuType == "M")
        {
            vo.Component = effPath.Contains('/') ? "Layout" : "ParentView";
            vo.AlwaysShow = true;
        }
        else
        {
            vo.Component = node.Component;
        }

        if (byParent.TryGetValue(node.MenuId, out var children) && children.Count > 0)
            vo.Children = children.Select(c => CreateRouter(c, byParent, c.Path ?? "")).ToList();

        return vo;
    }

    // 复刻 NestJS firstToUpper：只去掉首个 '/'，trim；空→null（不设 name）；否则整体小写后首字母大写
    private static string? FirstToUpper(string pathStr)
    {
        var idx = pathStr.IndexOf('/');
        var str = (idx >= 0 ? pathStr.Remove(idx, 1) : pathStr).Trim();
        if (str.Length == 0) return null;
        var lower = str.ToLowerInvariant();
        var first = str[0];
        var pos = lower.IndexOf(first);
        return pos >= 0 ? lower.Remove(pos, 1).Insert(pos, char.ToUpperInvariant(first).ToString()) : lower;
    }
}
