namespace QAdmin.Modules.Monitor;

// 定时任务 handler 注册表（对齐 NestJS JobService.handlers）。
// invoke_target = handler key；各后端各自实现同名 handler，未注册的本端跳过（交给实现了的后端）。
// 基座内置 demo（纯演示无副作用），与 NestJS 一致。新增/编辑 job 时校验 invoke_target 必须已注册。
public static class JobHandlers
{
    public static readonly Dictionary<string, Func<Task>> Map = new()
    {
        ["demo"] = async () =>
        {
            Console.WriteLine($"demo 定时任务执行 {DateTime.UtcNow:O}");
            await Task.Delay(TimeSpan.FromSeconds(10));
        },
    };

    public static bool Has(string? invokeTarget) => !string.IsNullOrEmpty(invokeTarget) && Map.ContainsKey(invokeTarget);
}
