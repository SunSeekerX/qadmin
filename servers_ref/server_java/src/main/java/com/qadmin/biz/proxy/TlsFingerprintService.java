package com.qadmin.biz.proxy;

import java.util.List;

import javax.net.ssl.SNIHostName;
import javax.net.ssl.SNIServerName;
import javax.net.ssl.SSLParameters;
import javax.net.ssl.SSLSocket;
import javax.net.ssl.SSLSocketFactory;

import java.net.InetSocketAddress;
import java.security.cert.Certificate;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.Map;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.qadmin.biz.proxy.dto.ProxyDto;
import com.qadmin.biz.proxy.entity.TlsFingerprintProfile;
import com.qadmin.biz.proxy.mapper.TlsFingerprintProfileMapper;
import com.qadmin.common.ApiException;
import com.qadmin.modules.system.i18n.BizErrors;
import com.qadmin.shared.RedisService;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.stereotype.Service;

// TLS 指纹配置服务（对齐 NestJS tls_fingerprint.service.ts + Go tls handler）
// CRUD + 变更广播（INCR 版本 + PUBLISH）+ test（按 profile 的 minVersion/maxVersion 建 TLS 连接验证握手）
// 注：Java 用 JSSE 无 utls 等价，无法精确伪造 ClientHello 指纹；test 按 TLS 版本 + ALPN 尽力验证握手，
//     cipher 顺序/扩展无法精确控制（utls 深度字段为 Go 专用）。种子内置档由 init.sql 灌入，本端不重复 seed。
@Service
public class TlsFingerprintService {

  private static final Logger log = LoggerFactory.getLogger(TlsFingerprintService.class);

  private final TlsFingerprintProfileMapper mapper;
  private final RedisService redis;
  private final ProxyTenant tenant;

  public TlsFingerprintService(TlsFingerprintProfileMapper mapper, RedisService redis, ProxyTenant tenant) {
    this.mapper = mapper;
    this.redis = redis;
    this.tenant = tenant;
  }

  // 变更广播：INCR 版本号 + PUBLISH 信号频道（对齐 notifyChanged）；订阅方收到后全量 reload
  private void notifyChanged() {
    try {
      Long version = redis.incr(ProxyPoolKeys.TLS_VERSION_KEY);
      redis.publish(ProxyPoolKeys.TLS_CHANGED_CHANNEL, String.valueOf(version));
    } catch (Exception e) {
      log.error("[proxy] TLS 指纹变更广播失败", e);
    }
  }

  // ========== CRUD ==========

  public List<TlsFingerprintProfile> findAll() {
    return mapper.selectList(tenant.<TlsFingerprintProfile>tlsQuery(true).orderByAsc("sort").orderByAsc("id"));
  }

  public TlsFingerprintProfile findById(Integer id) {
    TlsFingerprintProfile profile = mapper.selectOne(tenant.<TlsFingerprintProfile>tlsQuery(true).eq("id", id));
    if (profile == null) throw BizErrors.bizError("NOT_FOUND");
    return profile;
  }

  public TlsFingerprintProfile create(ProxyDto.CreateTlsProfile dto) {
    TlsFingerprintProfile p = new TlsFingerprintProfile();
    p.setTenantId(tenant.id());
    p.setName(dto.getName());
    p.setDescription(dto.getDescription());
    p.setCiphers(dto.getCiphers());
    p.setEcdhCurve(dto.getEcdhCurve());
    p.setSigalgs(dto.getSigalgs());
    p.setAlpnProtocols(dto.getAlpnProtocols());
    p.setMinVersion(dto.getMinVersion());
    p.setMaxVersion(dto.getMaxVersion());
    p.setIsBuiltin(0);
    p.setStatus(1);
    p.setSort(0);
    mapper.insert(p);
    notifyChanged();
    return p;
  }

  // 更新（合并非空字段；内置档不可改 isBuiltin）
  public void update(Integer id, ProxyDto.CreateTlsProfile dto) {
    TlsFingerprintProfile p = mapper.selectOne(tenant.<TlsFingerprintProfile>tlsQuery(false).eq("id", id));
    if (p == null) throw BizErrors.bizError("NOT_FOUND");
    if (dto.getName() != null) p.setName(dto.getName());
    if (dto.getDescription() != null) p.setDescription(dto.getDescription());
    if (dto.getCiphers() != null) p.setCiphers(dto.getCiphers());
    if (dto.getEcdhCurve() != null) p.setEcdhCurve(dto.getEcdhCurve());
    if (dto.getSigalgs() != null) p.setSigalgs(dto.getSigalgs());
    if (dto.getAlpnProtocols() != null) p.setAlpnProtocols(dto.getAlpnProtocols());
    if (dto.getMinVersion() != null) p.setMinVersion(dto.getMinVersion());
    if (dto.getMaxVersion() != null) p.setMaxVersion(dto.getMaxVersion());
    if (dto.getStatus() != null) p.setStatus(dto.getStatus());
    if (dto.getSort() != null) p.setSort(dto.getSort());
    mapper.updateById(p);
    notifyChanged();
  }

  public void remove(Integer id) {
    TlsFingerprintProfile p = mapper.selectOne(tenant.<TlsFingerprintProfile>tlsQuery(false).eq("id", id));
    if (p == null) throw BizErrors.bizError("NOT_FOUND");
    if (p.getIsBuiltin() != null && p.getIsBuiltin() == 1) throw new ApiException("内置配置不可删除");
    mapper.deleteById(id);
    notifyChanged();
  }

  // ========== 测试握手 ==========
  // 按 profile 的 TLS 版本 + ALPN 建 TLS 连接，返回 { protocol, cipher, authorized, error? }
  public Map<String, Object> testProfile(String host, Integer port, Integer profileId) {
    int p = (port == null || port <= 0) ? 443 : port;
    Map<String, Object> result = new LinkedHashMap<>();

    String minVer = null, maxVer = null;
    List<String> alpn = null;
    if (profileId != null && profileId > 0) {
      TlsFingerprintProfile profile = findById(profileId);
      minVer = profile.getMinVersion();
      maxVer = profile.getMaxVersion();
      alpn = profile.getAlpnProtocols();
    }

    SSLSocket socket = null;
    try {
      SSLSocketFactory factory = (SSLSocketFactory) SSLSocketFactory.getDefault();
      socket = (SSLSocket) factory.createSocket();
      socket.connect(new InetSocketAddress(host, p), 10_000);
      socket.setSoTimeout(10_000);

      SSLParameters params = socket.getSSLParameters();
      params.setServerNames(List.<SNIServerName>of(new SNIHostName(host)));
      // TLS 版本范围（尽力：JSSE 按 setProtocols 限定可协商版本）
      List<String> protos = mapProtocols(minVer, maxVer);
      if (!protos.isEmpty()) params.setProtocols(protos.toArray(new String[0]));
      if (alpn != null && !alpn.isEmpty()) params.setApplicationProtocols(alpn.toArray(new String[0]));
      socket.setSSLParameters(params);

      socket.startHandshake();
      var session = socket.getSession();
      result.put("protocol", session.getProtocol());
      result.put("cipher", session.getCipherSuite());
      Certificate[] peer;
      boolean authorized = false;
      try {
        peer = session.getPeerCertificates();
        authorized = peer != null && peer.length > 0;
      } catch (Exception ignore) {}
      result.put("authorized", authorized);
      return result;
    } catch (Exception e) {
      result.put("protocol", "error");
      result.put("cipher", "error");
      result.put("authorized", false);
      result.put("error", e.getMessage());
      return result;
    } finally {
      if (socket != null) {
        try { socket.close(); } catch (Exception ignore) {}
      }
    }
  }

  // TLSv1.2/TLSv1.3 → JSSE 协议名（min..max 区间）
  private List<String> mapProtocols(String minVer, String maxVer) {
    List<String> all = List.of("TLSv1.2", "TLSv1.3");
    int min = "TLSv1.3".equals(minVer) ? 1 : 0;
    int max = "TLSv1.2".equals(maxVer) ? 0 : 1;
    List<String> result = new ArrayList<>();
    for (int i = min; i <= max && i < all.size(); i++) result.add(all.get(i));
    return result;
  }
}
