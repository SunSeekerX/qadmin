using Microsoft.Extensions.Logging.Abstractions;
using System.Text.Json;

namespace QAdmin.Modules.Monitor;

internal static class WorkerStreamChecks
{
    public static async Task RunAsync()
    {
        var samples = 0;
        var cpu = 1;
        using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
        using var feed = new WorkerStreamFeed(() =>
        {
            Interlocked.Increment(ref samples);
            return Task.FromResult<object>(new { workers = new[] { new { id = "fixture" } }, metrics = new { cpu }, slots = new { } });
        }, NullLogger<WorkerStreamFeed>.Instance, TimeSpan.FromMilliseconds(40));
        await feed.StartAsync(timeout.Token);
        var first = feed.Subscribe();
        var firstValue = await first.Reader.ReadAsync(timeout.Token);
        var second = feed.Subscribe();
        Check(await second.Reader.ReadAsync(timeout.Token) == firstValue, "new subscribers receive the shared latest snapshot");
        using (var data = JsonDocument.Parse(firstValue)) Check(data.RootElement.EnumerateObject().Select(item => item.Name).SequenceEqual(new[] { "cluster" }), "worker feed must expose cluster only");
        Check(WorkerStreamFeed.Frame(null, firstValue).StartsWith("event: snapshot\n"), "initial frame");
        Check(WorkerStreamFeed.Frame(firstValue, firstValue) == ": heartbeat\n\n", "unchanged data only sends heartbeat");
        cpu = 2;
        string changed;
        do { changed = await first.Reader.ReadAsync(timeout.Token); } while (changed == firstValue);
        Check(WorkerStreamFeed.Frame(firstValue, changed).StartsWith("event: patch\n"), "changed frame");
        await Task.Delay(130, timeout.Token);
        Check(second.Reader.TryRead(out var newest) && newest == changed && !second.Reader.TryRead(out _), "slow subscriber keeps only latest frame");
        first.Dispose();
        second.Dispose();
        var stoppedAt = samples;
        await Task.Delay(100, timeout.Token);
        Check(samples == stoppedAt, "last unsubscribe stops sampling");
        using var resumed = feed.Subscribe();
        Check(WorkerStreamFeed.Frame(null, await resumed.Reader.ReadAsync(timeout.Token)).StartsWith("event: snapshot\n"), "reconnect receives a complete snapshot");
        await feed.StopAsync(timeout.Token);
        Check(!await resumed.Reader.WaitToReadAsync(timeout.Token), "shutdown completes all subscribers");
        var action = typeof(DashboardController).GetMethod(nameof(DashboardController.WorkerStream))!;
        Check(action.IsDefined(typeof(QAdmin.Common.KeepAttribute), true), "SSE bypasses JSON envelope and response buffering");
        var permission = action.GetCustomAttributes(typeof(Middleware.RequiresPermissionsAttribute), true).Cast<Middleware.RequiresPermissionsAttribute>().Single();
        Check(permission.Perms.SequenceEqual(new[] { "monitor:resource:list" }), "resource permission is independent from dashboard permission");
        Console.WriteLine("worker stream checks passed: shared sampling, bounded queue, snapshot/patch/heartbeat, unsubscribe, reconnect, shutdown, resource permission");
    }

    private static void Check(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
