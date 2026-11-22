require 'json'
require 'socket'
require 'openssl'

# TLS 指纹配置服务：CRUD + 版本广播（INCR qadmin:tls_fp:version + PUBLISH qadmin:tls_fp:changed）
# 逐字对齐 NestJS TlsFingerprintService(tls_fingerprint.service.ts) 的管理面 + 版本广播契约
#
# 内置种子（Chrome/Firefox/Safari/Node.js 指纹）已由 init.sql 灌入（部署即全新），本端不重复 seed。
# 热路径 toTlsConnectOptions / L1 缓存 / 版本轮询兜底：Ruby 为参考实现不承载代理转发流量，
# 仅维护「DB + 版本广播」让承载流量的后端（NestJS/Go/Rust）据 changed 广播重建各自缓存，记 knownGap。
#
# JSON 列 alpn_protocols：AR 读出可能是字符串/数组，service 显式 JSON.parse；写入显式 JSON.generate（跨端逐字一致）
class TlsFingerprintService
  TEST_TIMEOUT = 10 # 秒

  class << self
    def redis = RedisConn.conn

    # ========== CRUD ==========

    def find_all
      readable_profiles.order(sort: :asc, id: :asc).map { |p| profile_row(p) }
    end

    def find_by_id(id)
      row = readable_profiles.where(id: id).first || raise(BizError.call('NOT_FOUND'))
      profile_row(row)
    end

    # 创建（isBuiltin=0/status=1/sort=0 固定）。对齐 NestJS create
    def create(dto)
      now = Time.now.utc
      attrs = {
        name: dto['name'], description: dto['description'],
        ciphers: dto['ciphers'], ecdh_curve: dto['ecdhCurve'], sigalgs: dto['sigalgs'],
        min_version: dto['minVersion'], max_version: dto['maxVersion'],
        is_builtin: 0, status: 1, sort: 0, create_time: now, update_time: now
      }
      attrs[:alpn_protocols] = dto['alpnProtocols'].nil? ? nil : JSON.generate(dto['alpnProtocols'])
      profile = BizTlsFingerprintProfile.new(attrs)
      profile.save!
      notify_changed
      profile_row(profile)
    end

    # 更新（partial：仅非 nil 字段）。对齐 NestJS update
    def update(id, dto)
      raise BizError.call('NOT_FOUND') unless BizTlsFingerprintProfile.where(id: id).exists?
      attrs = { update_time: Time.now.utc }
      attrs[:name] = dto['name'] unless dto['name'].nil?
      attrs[:description] = dto['description'] unless dto['description'].nil?
      attrs[:ciphers] = dto['ciphers'] unless dto['ciphers'].nil?
      attrs[:ecdh_curve] = dto['ecdhCurve'] unless dto['ecdhCurve'].nil?
      attrs[:sigalgs] = dto['sigalgs'] unless dto['sigalgs'].nil?
      attrs[:min_version] = dto['minVersion'] unless dto['minVersion'].nil?
      attrs[:max_version] = dto['maxVersion'] unless dto['maxVersion'].nil?
      attrs[:status] = dto['status'] unless dto['status'].nil?
      attrs[:sort] = dto['sort'] unless dto['sort'].nil?
      attrs[:alpn_protocols] = JSON.generate(dto['alpnProtocols']) unless dto['alpnProtocols'].nil?
      BizTlsFingerprintProfile.where(id: id).update_all(attrs)
      notify_changed
      find_by_id(id)
    end

    # 删除。对齐 NestJS remove（配置不存在抛错）
    def remove(id)
      profile = BizTlsFingerprintProfile.where(id: id).first || raise(BizError.call('NOT_FOUND'))
      raise ApiException.new('内置配置不可删除') if profile.is_builtin == 1

      BizTlsFingerprintProfile.where(id: id).delete_all
      notify_changed
    end

    # ========== 测试 ==========

    # 用指定指纹配置（或默认 TLS）连目标，返回协商出的协议/cipher。对齐 NestJS testProfile
    # Ruby OpenSSL 支持 ciphers/min_version/max_version；ALPN 设置；ecdhCurve/sigalgs 不暴露设置接口记 knownGap
    def test_profile(host, port, profile_id)
      port = (port.nil? || port.to_i.zero?) ? 443 : port.to_i
      opts = tls_connect_options(profile_id)
      sock = nil
      ssl = nil
      begin
        sock = Socket.tcp(host, port, connect_timeout: TEST_TIMEOUT)
        ctx = OpenSSL::SSL::SSLContext.new
        ctx.verify_mode = OpenSSL::SSL::VERIFY_NONE
        ctx.ciphers = opts['ciphers'] if opts['ciphers']
        ctx.min_version = openssl_version(opts['minVersion']) if opts['minVersion']
        ctx.max_version = openssl_version(opts['maxVersion']) if opts['maxVersion']
        ctx.alpn_protocols = opts['alpnProtocols'] if opts['alpnProtocols']
        ssl = OpenSSL::SSL::SSLSocket.new(sock, ctx)
        ssl.hostname = host
        ssl.connect
        cipher = ssl.cipher # [name, version, bits, alg_bits]
        { 'protocol' => ssl.ssl_version || 'unknown',
          'cipher' => cipher ? "#{cipher[0]} (#{cipher[1]})" : 'unknown',
          'authorized' => ssl.verify_result == OpenSSL::X509::V_OK }
      rescue StandardError => e
        warn e.full_message
        { 'protocol' => 'error', 'cipher' => 'error', 'authorized' => false, 'error' => e.message }
      ensure
        ssl&.close rescue nil
        sock&.close rescue nil
      end
    end

    private

    def readable_profiles
      query = BizTlsFingerprintProfile.unscoped
      return query unless TenantContext.enabled? && !TenantContext.ignore?

      query.where('tenant_id = ? OR (tenant_id = 0 AND is_builtin = 1)', BizTlsFingerprintProfile.current_tenant_id)
    end

    # 发布配置变更：INCR version + PUBLISH changed（承载流量后端据此重建 TLS 缓存）。对齐 NestJS notifyChanged
    def notify_changed
      version = redis.incr(ProxyRedisKeys::TLS_FP_VERSION)
      redis.publish(ProxyRedisKeys::TLS_FP_CHANGED_CHANNEL, version.to_s)
    end

    # 解析指纹配置为连接选项（profileId=0/nil 用默认；-1 从启用配置随机）。对齐 NestJS toTlsConnectOptions
    def tls_connect_options(profile_id)
      return {} if profile_id.nil? || profile_id.to_i.zero?

      profile =
        if profile_id.to_i == -1
          enabled = readable_profiles.where(status: 1).to_a
          enabled.empty? ? nil : enabled.sample
        else
          readable_profiles.where(id: profile_id.to_i).first || raise(BizError.call('NOT_FOUND'))
        end
      return {} if profile.nil?

      opts = {}
      opts['ciphers'] = profile.ciphers if profile.ciphers && !profile.ciphers.empty?
      opts['minVersion'] = profile.min_version if profile.min_version && !profile.min_version.empty?
      opts['maxVersion'] = profile.max_version if profile.max_version && !profile.max_version.empty?
      alpn = parse_json(profile.alpn_protocols)
      opts['alpnProtocols'] = alpn if alpn.is_a?(Array) && !alpn.empty?
      opts
    end

    # TLSv1.2 / TLSv1.3 字符串 → OpenSSL 版本常量
    def openssl_version(str)
      { 'TLSv1.2' => OpenSSL::SSL::TLS1_2_VERSION, 'TLSv1.3' => OpenSSL::SSL::TLS1_3_VERSION }[str]
    end

    def parse_json(val)
      return nil if val.nil?
      return val if val.is_a?(Hash) || val.is_a?(Array)

      JSON.parse(val.to_s)
    rescue JSON::ParserError => e
      warn e.full_message
      nil
    end

    def profile_row(p)
      {
        'id' => p.id, 'tenantId' => p.tenant_id, 'name' => p.name, 'description' => p.description,
        'ciphers' => p.ciphers, 'ecdhCurve' => p.ecdh_curve, 'sigalgs' => p.sigalgs,
        'alpnProtocols' => parse_json(p.alpn_protocols),
        'minVersion' => p.min_version, 'maxVersion' => p.max_version,
        'enableGrease' => p.enable_grease,
        'cipherSuitesRaw' => parse_json(p.cipher_suites_raw), 'curvesRaw' => parse_json(p.curves_raw),
        'pointFormats' => parse_json(p.point_formats), 'signatureAlgsRaw' => parse_json(p.signature_algs_raw),
        'supportedVersions' => parse_json(p.supported_versions), 'keyShareGroups' => parse_json(p.key_share_groups),
        'pskModes' => parse_json(p.psk_modes), 'extensions' => parse_json(p.extensions),
        'isBuiltin' => p.is_builtin, 'status' => p.status, 'sort' => p.sort,
        'createTime' => p.create_time, 'updateTime' => p.update_time,
        'createBy' => p.create_by, 'updateBy' => p.update_by, 'remark' => p.remark
      }
    end
  end
end
