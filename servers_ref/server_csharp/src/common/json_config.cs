using System.Text.Json;
using System.Text.Json.Serialization;

namespace QAdmin.Common;

// 全局 JSON 口径：camelCase（对齐 TypeORM 实体属性名），DateTime 输出 ISO-8601 UTC（对齐 NestJS Date.toISOString）
public static class JsonConfig
{
    public static readonly JsonSerializerOptions Options = Build();

    public static JsonSerializerOptions Build()
    {
        var o = new JsonSerializerOptions
        {
            PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
            DefaultIgnoreCondition = JsonIgnoreCondition.Never,
            Encoder = System.Text.Encodings.Web.JavaScriptEncoder.UnsafeRelaxedJsonEscaping,
        };
        o.Converters.Add(new UtcDateTimeConverter());
        o.Converters.Add(new NullableUtcDateTimeConverter());
        return o;
    }
}

// DB 存 UTC（Kind 多为 Unspecified）；序列化为 ISO-8601 带 Z，前端按业务时区展示
public sealed class UtcDateTimeConverter : JsonConverter<DateTime>
{
    public override DateTime Read(ref Utf8JsonReader reader, Type t, JsonSerializerOptions o)
    {
        var s = reader.GetString();
        if (string.IsNullOrEmpty(s)) return default;
        // 容忍 ISO 与 "yyyy-MM-dd HH:mm:ss"
        if (DateTime.TryParse(s, null, System.Globalization.DateTimeStyles.AdjustToUniversal | System.Globalization.DateTimeStyles.AssumeUniversal, out var dt))
            return dt;
        return DateTime.Parse(s);
    }

    public override void Write(Utf8JsonWriter writer, DateTime value, JsonSerializerOptions o)
    {
        var utc = value.Kind == DateTimeKind.Unspecified
            ? DateTime.SpecifyKind(value, DateTimeKind.Utc)
            : value.ToUniversalTime();
        writer.WriteStringValue(utc.ToString("yyyy-MM-ddTHH:mm:ss.fffZ"));
    }
}

public sealed class NullableUtcDateTimeConverter : JsonConverter<DateTime?>
{
    private readonly UtcDateTimeConverter _inner = new();

    public override DateTime? Read(ref Utf8JsonReader reader, Type t, JsonSerializerOptions o)
    {
        if (reader.TokenType == JsonTokenType.Null) return null;
        var s = reader.GetString();
        if (string.IsNullOrEmpty(s)) return null;
        return _inner.Read(ref reader, typeof(DateTime), o);
    }

    public override void Write(Utf8JsonWriter writer, DateTime? value, JsonSerializerOptions o)
    {
        if (value is null) { writer.WriteNullValue(); return; }
        _inner.Write(writer, value.Value, o);
    }
}
