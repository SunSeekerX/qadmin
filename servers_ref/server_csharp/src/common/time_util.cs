using System.Globalization;

namespace QAdmin.Common;

// 服务器/DB 用 UTC，业务时区通过 BIZ_TIMEZONE 配置（默认 Asia/Shanghai）。转换只在边界做。
public static class TimeUtil
{
    public static readonly TimeZoneInfo BizTz = LoadBizTimezone();
    public const string DateTimeFmt = "yyyy-MM-dd HH:mm:ss";
    public const string DateFmt = "yyyy-MM-dd";

    private static TimeZoneInfo LoadBizTimezone()
    {
        var tz = Environment.GetEnvironmentVariable("BIZ_TIMEZONE") ?? "Asia/Shanghai";
        try { return TimeZoneInfo.FindSystemTimeZoneById(tz); }
        catch
        {
            try { return TimeZoneInfo.FindSystemTimeZoneById("China Standard Time"); }
            catch { return TimeZoneInfo.CreateCustomTimeZone("CST+8", TimeSpan.FromHours(8), "CST+8", "CST+8"); }
        }
    }

    public static DateTime NowUtc => DateTime.UtcNow;

    // UTC → 业务时区字符串
    public static string FormatBizTime(DateTime utc)
    {
        var u = utc.Kind == DateTimeKind.Unspecified ? DateTime.SpecifyKind(utc, DateTimeKind.Utc) : utc.ToUniversalTime();
        return TimeZoneInfo.ConvertTimeFromUtc(u, BizTz).ToString(DateTimeFmt);
    }

    public static string BizNowString() => FormatBizTime(DateTime.UtcNow);

    // 业务时区字符串 → UTC
    public static DateTime ParseBizTimeToUtc(string s)
    {
        // RoundtripKind：字符串含 Z/显式偏移 → Kind=Utc/Local；无偏移 → Kind=Unspecified
        var dt = DateTime.Parse(s.Trim(), CultureInfo.InvariantCulture, DateTimeStyles.RoundtripKind);
        return dt.Kind == DateTimeKind.Unspecified
            ? TimeZoneInfo.ConvertTimeToUtc(dt, BizTz)  // 无偏移：按业务时区墙钟解释再转 UTC
            : dt.ToUniversalTime();                     // 含 Z/偏移：按其偏移转 UTC
    }

    // 业务时区「endDate 次日 00:00」→ UTC：先对日期做日历天+1，再按业务时区解释为该日 00:00 转 UTC（DST 安全）。
    // 用于日期范围上界，逐字镜像 NestJS env.ts bizDateRangeToUtc 的 end（避免 ParseBizTimeToUtc(end).AddDays(1) 在 DST 区变成 UTC+24h 偏移）
    public static DateTime BizDateNextDayUtc(string endDate)
    {
        var nextDay = DateTime.SpecifyKind(DateTime.Parse(endDate, CultureInfo.InvariantCulture).Date.AddDays(1), DateTimeKind.Unspecified);
        return TimeZoneInfo.ConvertTimeToUtc(nextDay, BizTz);
    }
}
