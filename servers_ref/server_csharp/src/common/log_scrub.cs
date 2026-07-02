using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;

namespace QAdmin.Common;

// 日志脱敏：按字段名 denylist 递归打码请求参数，防密码/第三方密钥写入操作日志、API 访问/错误日志。
// 对齐 NestJS log_scrub.ts：命中字段名整值替换为掩码，命中即认为敏感（密码/密钥/令牌/盐/凭据等）。
public static class LogScrub
{
    private static readonly Regex SensitiveField =
        new("pass|pwd|secret|token|apikey|accesskey|secretkey|privatekey|salt|credential|authorization",
            RegexOptions.IgnoreCase | RegexOptions.Compiled);

    private const string Mask = "***";

    // 序列化对象 → 解析 JsonNode → 递归打码 → 输出脱敏后的 JSON 串
    public static string SerializeScrubbed(object value, JsonSerializerOptions options)
    {
        var json = JsonSerializer.Serialize(value, options);
        try
        {
            var node = JsonNode.Parse(json);
            Scrub(node);
            return node?.ToJsonString(options) ?? json;
        }
        catch { return json; }
    }

    private static void Scrub(JsonNode? node)
    {
        if (node is JsonObject obj)
        {
            foreach (var key in obj.Select(kv => kv.Key).ToList())
            {
                if (SensitiveField.IsMatch(key)) obj[key] = Mask;
                else Scrub(obj[key]);
            }
        }
        else if (node is JsonArray arr)
        {
            foreach (var item in arr) Scrub(item);
        }
    }
}
