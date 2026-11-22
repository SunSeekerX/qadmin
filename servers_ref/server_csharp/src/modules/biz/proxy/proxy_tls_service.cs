using System.Net.Security;
using System.Net.Sockets;
using System.Security.Authentication;
using System.Security.Cryptography.X509Certificates;
using SqlSugar;
using QAdmin.Common;
using QAdmin.Modules.System;
using QAdmin.Infrastructure.Redis;
using StackExchange.Redis;

namespace QAdmin.Modules.Biz;

// TLS 指纹配置管理 + 测试。权威：NestJS tls_fingerprint.service.ts。
// 内置 5 个配置已在 init.sql 种子（id 10-14），本端不再 seed。
// 测试：.NET SslStream 按 profile 的 minVersion/maxVersion/ciphers 尽力发起握手，返回协商的协议与 cipher。
//   - .NET 不支持像 Node 那样按 OpenSSL cipher 字符串精确控制 ClientHello 指纹（无 utls 等价）；
//     仅能设置 SslProtocols（版本）+ CipherSuitesPolicy（Linux 上有限支持）。ecdhCurve/sigalgs/ALPN 顺序等
//     底层指纹无法精确复刻 → test 只验「能否握手 + 协商出的版本/cipher」，note 注明。
public sealed class ProxyTlsService
{
    private readonly ISqlSugarClient _db;
    private readonly IConnectionMultiplexer _mux;

    public ProxyTlsService(ISqlSugarClient db, IConnectionMultiplexer mux) { _db = db; _mux = mux; }

    private async Task NotifyChangedAsync()
    {
        var db = _mux.GetDatabase();
        var version = await db.StringIncrementAsync(ProxyKeys.TlsVersion);
        await db.PublishAsync(RedisChannel.Literal(ProxyKeys.TlsChangedChannel), version.ToString());
    }

    public async Task<List<BizTlsFingerprintProfile>> FindAllAsync() =>
        await ProxyTenant.TlsQuery(_db, true).OrderBy(t => t.Sort).OrderBy(t => t.Id).ToListAsync();

    public async Task<BizTlsFingerprintProfile> FindByIdAsync(int id) =>
        await ProxyTenant.TlsQuery(_db, true).Where(t => t.Id == id).FirstAsync() ?? throw BizErrors.BizError("NOT_FOUND");

    public async Task<BizTlsFingerprintProfile> CreateAsync(ReqCreateTlsProfile dto, string operatorName)
    {
        var now = TimeUtil.NowUtc;
        var p = new BizTlsFingerprintProfile
        {
            TenantId = ProxyTenant.Id,
            Name = dto.Name,
            Description = dto.Description,
            Ciphers = dto.Ciphers,
            EcdhCurve = dto.EcdhCurve,
            Sigalgs = dto.Sigalgs,
            AlpnProtocols = dto.AlpnProtocols,
            MinVersion = dto.MinVersion,
            MaxVersion = dto.MaxVersion,
            IsBuiltin = 0, Status = 1, Sort = 0,
            CreateBy = operatorName, UpdateBy = operatorName, CreateTime = now, UpdateTime = now,
        };
        p.Id = await _db.Insertable(p).ExecuteReturnIdentityAsync();
        await NotifyChangedAsync();
        return p;
    }

    public async Task UpdateAsync(int id, ReqUpdateTlsProfile dto, string operatorName)
    {
        var p = await ProxyTenant.TlsQuery(_db, false).Where(t => t.Id == id).FirstAsync();
        if (p == null) throw BizErrors.BizError("NOT_FOUND");
        if (dto.Name != null) p.Name = dto.Name;
        if (dto.Description != null) p.Description = dto.Description;
        if (dto.Ciphers != null) p.Ciphers = dto.Ciphers;
        if (dto.EcdhCurve != null) p.EcdhCurve = dto.EcdhCurve;
        if (dto.Sigalgs != null) p.Sigalgs = dto.Sigalgs;
        if (dto.AlpnProtocols != null) p.AlpnProtocols = dto.AlpnProtocols;
        if (dto.MinVersion != null) p.MinVersion = dto.MinVersion;
        if (dto.MaxVersion != null) p.MaxVersion = dto.MaxVersion;
        if (dto.Status != null) p.Status = dto.Status.Value;
        if (dto.Sort != null) p.Sort = dto.Sort.Value;
        p.UpdateBy = operatorName;
        p.UpdateTime = TimeUtil.NowUtc;
        await _db.Updateable(p).ExecuteCommandAsync();
        await NotifyChangedAsync();
    }

    public async Task RemoveAsync(int id)
    {
        var p = await ProxyTenant.TlsQuery(_db, false).Where(t => t.Id == id).FirstAsync();
        if (p == null) throw BizErrors.BizError("NOT_FOUND");
        if (p.IsBuiltin == 1) throw new ApiException("内置配置不可删除");
        await _db.Deleteable<BizTlsFingerprintProfile>().Where(t => t.Id == id && t.TenantId == p.TenantId).ExecuteCommandAsync();
        await NotifyChangedAsync();
    }

    // 测试握手：连 host:port，按 profile 版本范围发起 TLS，返回协商结果。
    public async Task<object> TestProfileAsync(string host, int port, int? profileId)
    {
        BizTlsFingerprintProfile? profile = null;
        if (profileId is > 0) profile = await FindByIdAsync(profileId.Value);

        try
        {
            using var tcp = new TcpClient();
            using var cts = new CancellationTokenSource(TimeSpan.FromMilliseconds(10_000));
            await tcp.ConnectAsync(host, port, cts.Token);
            await using var ssl = new SslStream(tcp.GetStream(), false, (_, _, _, _) => true); // rejectUnauthorized:false 等价

            var sslOptions = new SslClientAuthenticationOptions
            {
                TargetHost = host,
                EnabledSslProtocols = ResolveProtocols(profile),
                RemoteCertificateValidationCallback = (_, _, _, _) => true,
            };
            if (profile?.AlpnProtocols is { Count: > 0 })
                sslOptions.ApplicationProtocols = profile.AlpnProtocols.Select(a => new SslApplicationProtocol(a)).ToList();

            await ssl.AuthenticateAsClientAsync(sslOptions, cts.Token);

            var protocol = ssl.SslProtocol switch
            {
                SslProtocols.Tls13 => "TLSv1.3",
                SslProtocols.Tls12 => "TLSv1.2",
                _ => ssl.SslProtocol.ToString(),
            };
            var cipher = ssl.NegotiatedCipherSuite.ToString();
            return new { protocol, cipher, authorized = ssl.IsAuthenticated };
        }
        catch (OperationCanceledException)
        {
            return new { protocol = "timeout", cipher = "timeout", authorized = false, error = "Connection timeout" };
        }
        catch (Exception e)
        {
            Serilog.Log.ForContext<ProxyTlsService>().Warning(e, "TLS 握手检测失败");
            return new { protocol = "error", cipher = "error", authorized = false, error = e.Message };
        }
    }

    // minVersion/maxVersion → SslProtocols 范围（缺省走系统默认 None=让 OS 协商）
    private static SslProtocols ResolveProtocols(BizTlsFingerprintProfile? p)
    {
        if (p == null) return SslProtocols.None;
        var min = p.MinVersion;
        var max = p.MaxVersion;
        // 仅 1.2 / 仅 1.3 / 1.2-1.3 三种常见组合，其余交系统默认
        if (min == "TLSv1.3") return SslProtocols.Tls13;
        if (max == "TLSv1.2") return SslProtocols.Tls12;
        if (min == "TLSv1.2" && max == "TLSv1.3") return SslProtocols.Tls12 | SslProtocols.Tls13;
        return SslProtocols.None;
    }
}
