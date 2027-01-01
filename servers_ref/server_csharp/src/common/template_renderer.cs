using System.Text.RegularExpressions;

namespace QAdmin.Common;

public static class TemplateRenderer
{
    // 纯函数：{key} 替换为 params[key]，缺失保留占位（对齐 NestJS render）
    public static string Render(string content, Dictionary<string, object>? prms)
    {
        if (prms == null) return content;
        return Regex.Replace(content, @"\{(\w+)\}", m =>
        {
            var key = m.Groups[1].Value;
            return prms.TryGetValue(key, out var v) && v != null ? v.ToString()! : $"{{{key}}}";
        });
    }
}
