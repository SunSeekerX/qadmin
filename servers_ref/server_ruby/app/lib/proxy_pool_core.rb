require 'json'
require 'securerandom'
require 'uri'

# 代理池核心 —— 纯函数 + 纯数据（无 DB/Redis 依赖）。逐行对齐 NestJS proxy_pool_core.ts 的纯函数部分
# Ruby 为参考实现，不承载业务流量，故仅含管理层需要的纯逻辑（配置清洗 / 静态配置构建 / URL 校验 / 三级合并）
# 运行态调度（滑动窗口/熔断器/慢启动/动态权重/Alias 路由抽样）见 NestJS proxy_pool_core.ts，Ruby 端记为 knownGap
module ProxyPoolCore
  module_function

  # 代理状态枚举（对齐 NestJS ProxyStatus）
  STATUS_ENABLED = 1
  STATUS_DISABLED = 2
  STATUS_FAULT = 3

  # 全局默认传输配置（对齐 NestJS DEFAULT_TRANSPORT_CONFIG）
  DEFAULT_TRANSPORT_CONFIG = {
    'tcpNoDelay' => true,
    'tcpKeepAlive' => true,
    'tcpKeepAliveInitialDelay' => 30_000,
    'connections' => 240,
    'pipelining' => 1,
    'allowH2' => false,
    'keepAliveTimeout' => 90_000,
    'keepAliveMaxTimeout' => 600_000,
    'headersTimeout' => 120_000,
    'bodyTimeout' => 600_000,
    'socksTimeout' => 10_000,
    'maxCachedSessions' => 100,
    'tlsFingerprintProfileId' => 0,
    'socksTlsVerify' => false
  }.freeze

  # 批量导入 URL 校验正则：protocol://[user:pass@]host:port
  # socks4 已移除，仅 socks5 家族 [人工决策-2026-06-08 03:13:58]
  URL_PATTERN = %r{\A(https?|socks5\+tls|socks5h|socks5)://([^:@]+:[^:@]+@)?[^:/?#]+:\d+\z}i

  # 清洗 transportConfig：去掉 nil 字段，空对象返回 nil（不存数据库）。对齐 NestJS sanitizeTransportConfig
  def sanitize_transport_config(tc)
    return nil if tc.nil?

    cleaned = {}
    tc.each { |k, v| cleaned[k] = v unless v.nil? }
    cleaned.empty? ? nil : cleaned
  end

  # 三级配置合并: global ← group ← proxy，nil 字段跳过。对齐 NestJS resolveTransportConfig
  def resolve_transport_config(global = nil, group = nil, proxy = nil)
    filter_defined = lambda do |obj|
      return {} if obj.nil?

      obj.reject { |_, v| v.nil? }
    end
    DEFAULT_TRANSPORT_CONFIG.merge(filter_defined.call(global)).merge(filter_defined.call(group)).merge(filter_defined.call(proxy))
  end

  # 实体行 → 静态配置（写 Redis configs Hash 的 JSON 形状，跨后端逐字一致）。对齐 NestJS buildStaticConfig
  # transport_config 入参为已解析的 Hash（service 负责 JSON.parse）
  def build_static_config(p, group_ids, transport_config)
    config = {
      'id' => p.id,
      'tenantId' => p.tenant_id,
      'name' => p.name,
      'url' => p.url,
      'status' => p.status,
      'isHealthy' => p.is_healthy == 1,
      'baseWeight' => p.base_weight || 30,
      'tier' => p.tier || 3,
      'groupIds' => group_ids,
      'softConcurrencyLimit' => p.soft_concurrency_limit || 0,
      'hardConcurrencyLimit' => p.hard_concurrency_limit || 0
    }
    config['transportConfig'] = transport_config unless transport_config.nil?
    config['expiresAtMs'] = (p.expires_at.to_f * 1000).to_i if p.expires_at
    config['fallbackMode'] = p.fallback_mode || 'none'
    config['backupProxyId'] = p.backup_proxy_id unless p.backup_proxy_id.nil?
    config['expiryWarnDays'] = p.expiry_warn_days || 0
    config
  end

  # 分组 → Redis groups Hash 的 JSON 形状。对齐 NestJS groupCache 形状
  def build_group_config(g, transport_config)
    config = { 'id' => g.id, 'tenantId' => g.tenant_id, 'name' => g.name, 'status' => g.status }
    config['transportConfig'] = transport_config unless transport_config.nil?
    config
  end

  # 批量校验 URL，返回 [valid_items, errors]。对齐 NestJS createMany 的校验
  def validate_batch_urls(items)
    valid = []
    errors = []
    items.each_with_index do |item, i|
      url = item['url'].to_s.strip
      if url.empty?
        errors << { 'index' => i, 'url' => item['url'], 'reason' => 'URL 为空' }
      elsif !URL_PATTERN.match?(url)
        errors << { 'index' => i, 'url' => url, 'reason' => 'URL 格式错误，需要 protocol://host:port' }
      else
        valid << item.merge('url' => url)
      end
    end
    [valid, errors]
  end

  # JSON 列解析（AR 读出可能是字符串或已解析 Hash/Array，统一成解析结果或 nil）
  def parse_json(val)
    return nil if val.nil?
    return val if val.is_a?(Hash) || val.is_a?(Array)

    JSON.parse(val.to_s)
  rescue JSON::ParserError => e
    warn e.full_message
    nil
  end

  # 脱敏代理 URL（去凭据）。对齐 NestJS maskProxyUrl
  def mask_proxy_url(url)
    u = URI.parse(url)
    u.user = '***' if u.user
    u.password = '***' if u.password
    u.to_s
  rescue StandardError => e
    warn e.full_message
    url
  end
end
