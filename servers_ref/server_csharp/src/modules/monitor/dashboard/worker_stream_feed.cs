using System.Text.Json;
using System.Threading.Channels;

namespace QAdmin.Modules.Monitor;

public sealed class WorkerStreamFeed : BackgroundService
{
    private readonly object _gate = new();
    private readonly HashSet<Channel<string>> _subscribers = new();
    private readonly SemaphoreSlim _wake = new(0, 1);
    private readonly Func<Task<object>> _collect;
    private readonly ILogger<WorkerStreamFeed> _logger;
    private readonly TimeSpan _interval;
    private string? _latest;
    private bool _stopped;

    public WorkerStreamFeed(IServiceScopeFactory scopes, ILogger<WorkerStreamFeed> logger)
        : this(async () =>
        {
            using var scope = scopes.CreateScope();
            return await scope.ServiceProvider.GetRequiredService<DashboardService>().GetClusterAsync();
        }, logger, TimeSpan.FromSeconds(5)) { }

    internal WorkerStreamFeed(Func<Task<object>> collect, ILogger<WorkerStreamFeed> logger, TimeSpan interval)
    {
        _collect = collect;
        _logger = logger;
        _interval = interval;
    }

    public Subscription Subscribe()
    {
        var channel = Channel.CreateBounded<string>(new BoundedChannelOptions(1)
        {
            SingleReader = true, SingleWriter = false, FullMode = BoundedChannelFullMode.DropOldest,
        });
        lock (_gate)
        {
            if (_stopped) channel.Writer.TryComplete();
            else
            {
                _subscribers.Add(channel);
                if (_latest is not null) channel.Writer.TryWrite(_latest);
                if (_wake.CurrentCount == 0) _wake.Release();
            }
        }
        return new Subscription(channel.Reader, () =>
        {
            lock (_gate)
            {
                _subscribers.Remove(channel);
                channel.Writer.TryComplete();
                if (_subscribers.Count == 0) _latest = null;
            }
        });
    }

    protected override async Task ExecuteAsync(CancellationToken stoppingToken)
    {
        try
        {
            while (!stoppingToken.IsCancellationRequested)
            {
                await _wake.WaitAsync(stoppingToken);
                while (!stoppingToken.IsCancellationRequested)
                {
                    lock (_gate) { if (_subscribers.Count == 0) break; }
                    try
                    {
                        var cluster = await _collect().WaitAsync(stoppingToken);
                        var payload = JsonSerializer.Serialize(new { cluster });
                        lock (_gate)
                        {
                            if (_subscribers.Count > 0) _latest = payload;
                            foreach (var subscriber in _subscribers) subscriber.Writer.TryWrite(payload);
                        }
                    }
                    catch (OperationCanceledException) when (stoppingToken.IsCancellationRequested) { break; }
                    catch (Exception error)
                    {
                        _logger.LogError(error, "Worker 指标推送采集失败");
                        lock (_gate)
                        {
                            foreach (var subscriber in _subscribers) subscriber.Writer.TryComplete(error);
                            _subscribers.Clear();
                            _latest = null;
                        }
                    }
                    await Task.Delay(_interval, stoppingToken);
                }
            }
        }
        catch (OperationCanceledException) when (stoppingToken.IsCancellationRequested) { }
        finally
        {
            lock (_gate)
            {
                _stopped = true;
                foreach (var subscriber in _subscribers) subscriber.Writer.TryComplete();
                _subscribers.Clear();
                _latest = null;
            }
        }
    }

    internal static string Frame(string? previous, string payload) => previous == payload
        ? ": heartbeat\n\n"
        : $"event: {(previous is null ? "snapshot" : "patch")}\ndata: {payload}\n\n";

    public sealed class Subscription(ChannelReader<string> reader, Action release) : IDisposable
    {
        public ChannelReader<string> Reader { get; } = reader;
        private Action? _release = release;
        public void Dispose() => Interlocked.Exchange(ref _release, null)?.Invoke();
    }
}
