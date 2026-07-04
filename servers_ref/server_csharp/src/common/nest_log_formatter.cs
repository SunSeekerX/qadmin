using System.Globalization;
using Serilog.Events;
using Serilog.Formatting;

namespace QAdmin.Common;

// 统一日志行格式（对齐 llysc/NestJS 与 server_go nest_encoder.go / server_rust pretty_log.rs）：
// [C#] PID  - YYYY/MM/DD HH:mm:ss  LEVEL [ctx] message
// 时间为业务时区墙钟（TimeUtil.BizTz）；Information 映射 "  LOG"（5 字符右对齐）
// ctx 取 SourceContext 最后一段（类名），无则 App；Warning 及以上由 Console sink 的 standardErrorFromLevel 分流到 stderr
public class NestLogFormatter : ITextFormatter
{
    private static readonly int Pid = Environment.ProcessId;

    public void Format(LogEvent logEvent, TextWriter output)
    {
        var time = TimeZoneInfo.ConvertTimeFromUtc(logEvent.Timestamp.UtcDateTime, TimeUtil.BizTz)
            .ToString("yyyy/MM/dd HH:mm:ss", CultureInfo.InvariantCulture);
        var level = logEvent.Level switch
        {
            LogEventLevel.Verbose => "TRACE",
            LogEventLevel.Debug => "DEBUG",
            LogEventLevel.Information => "  LOG",
            LogEventLevel.Warning => " WARN",
            LogEventLevel.Error => "ERROR",
            LogEventLevel.Fatal => "FATAL",
            _ => logEvent.Level.ToString(),
        };
        var ctx = "App";
        if (logEvent.Properties.TryGetValue("SourceContext", out var sourceContext)
            && sourceContext is ScalarValue { Value: string name } && name.Length > 0)
            ctx = name[(name.LastIndexOf('.') + 1)..];
        output.Write($"[C#] {Pid}  - {time}  {level} [{ctx}] ");
        output.Write(logEvent.RenderMessage(CultureInfo.InvariantCulture));
        output.WriteLine();
        if (logEvent.Exception != null) output.WriteLine(logEvent.Exception.ToString());
    }
}
