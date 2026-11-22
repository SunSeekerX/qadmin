require 'json'
require 'socket'
require 'active_support/time'

# 代理池管理服务：代理/分组/关联 CRUD + 路由表 Redis 同步（configs/groups/members Hash + routeVersion INCR + config-changed 广播）
#  + 传输层配置 + 健康检查配置
# 逐行对齐 NestJS ProxyPoolService(proxy_pool.service.ts) 的管理面（CRUD + Redis 写路径：MySQL → Redis → INCR → PUBLISH）
#
# 运行态调度（L1 内存路由表/滑动窗口/熔断器/Alias 抽样/per-context stats 聚合）NestJS 在本服务内承载，
# Ruby 为参考实现不承载业务流量，仅维护「Redis configs/groups/members + routeVersion」这一份跨后端共享的路由表数据源，
# 让承载流量的后端（NestJS/Go/Rust）能读到 Ruby 写入的代理变更。本端不建内存路由表，记 knownGap。
#
# JSON 列 transport_config / config_json：AR 读出为字符串，service 显式 JSON.parse；写入显式 JSON.generate（跨端逐字一致）
class ProxyPoolService
  HEALTH_CONFIG_KEY = 'health_check'.freeze
  TRANSPORT_CONFIG_KEY = 'transport'.freeze

  class << self
    def redis = RedisConn.conn

    # proxy_pool 专用分片 ID：跨实例全局唯一（hostname 区分实例）
    def shard_id = @shard_id ||= "#{Socket.gethostname}_#{ENV['NODE_APP_INSTANCE'] || '0'}_#{Process.pid}"

    # ========== 启动：seed-if-absent（Redis 为空时从 MySQL 种子，抢锁防多实例并发）==========

    def ensure_redis_state
      if redis.exists?(ProxyRedisKeys::CONFIGS)
        return
      end

      token = CronLock.try_acquire(ProxyRedisKeys::SEED_LOCK, ProxyRedisKeys::SYNC_LOCK_TTL_MS)
      if token.nil?
        return # 他端正在种子，跳过
      end

      begin
        return if redis.exists?(ProxyRedisKeys::CONFIGS) # 双检

        TenantContext.run_ignore { seed_configs_to_redis }
      ensure
        CronLock.release(ProxyRedisKeys::SEED_LOCK, token)
      end
    rescue StandardError => e
      warn e.full_message
    end

    # seed-if-absent：用 HSETNX 逐条种子，不 DEL 共享 key。对齐 NestJS seedConfigsToRedis
    def seed_configs_to_redis
      group_members = build_group_members_map
      redis.pipelined do |pipe|
        all_proxy_configs.each do |id, config|
          pipe.hsetnx(ProxyRedisKeys::CONFIGS, id.to_s, JSON.generate(config))
        end
        all_group_configs.each do |id, group|
          pipe.hsetnx(ProxyRedisKeys::GROUPS, id.to_s, JSON.generate(group))
        end
        group_members.each do |gid, proxy_ids|
          pipe.sadd(ProxyRedisKeys.group_members(gid), proxy_ids.map(&:to_s)) unless proxy_ids.empty?
        end
        pipe.setnx(ProxyRedisKeys::ROUTE_VERSION, '1')
      end
    end

    # 发布配置变更：INCR routeVersion + PUBLISH config-changed（承载流量后端据此重建路由表）
    # 对齐 NestJS publishConfigChanged
    def publish_config_changed
      version = redis.incr(ProxyRedisKeys::ROUTE_VERSION)
      redis.publish(ProxyRedisKeys::CONFIG_CHANGED_CHANNEL, version.to_s)
    end

    # ========== 初始化数据 ==========

    # 页面初始化数据（代理+分组+关联+健康检查配置+传输配置）。对齐 NestJS getInitData
    def init_data
      proxies = BizProxy.order(id: :desc).map { |p| proxy_row(p) }
      groups = BizProxyGroup.order(sort: :asc, id: :asc).map { |g| group_row(g) }
      proxy_groups = {}
      BizProxyGroupRel.all.each do |rel|
        (proxy_groups[rel.proxy_id] ||= []) << rel.group_id
      end
      {
        'proxies' => { 'rows' => proxies, 'total' => proxies.length },
        'groups' => { 'rows' => groups },
        'proxyGroups' => proxy_groups,
        'healthCheckConfig' => get_health_check_config,
        'transportConfig' => get_transport_config
      }
    end

    # 路由表状态（调试）。对齐 NestJS getRouteStats（Ruby 无内存路由表，从 Redis 读 version）
    def route_stats
      {
        'workerId' => "ruby-#{shard_id}",
        'version' => redis.get(ProxyRedisKeys::ROUTE_VERSION).to_i,
        'configsSize' => BizProxy.count,
        'groupsSize' => BizProxyGroup.count
      }
    end

    # ========== 代理 CRUD ==========

    # 列表查询（支持分页和筛选）。对齐 NestJS findAll
    def find_all(name: nil, status: nil, is_healthy: nil, group_id: nil, page_num: nil, page_size: nil)
      q = BizProxy.all
      if group_id
        q = q.joins("INNER JOIN biz_proxy_group_rel ON biz_proxy_group_rel.proxy_id = biz_proxy.id")
             .where('biz_proxy_group_rel.group_id = ?', group_id)
        q = q.where('biz_proxy_group_rel.tenant_id = ?', BizProxy.current_tenant_id) if TenantContext.enabled? && !TenantContext.ignore?
      end
      q = q.where('name LIKE ?', "%#{name}%") if name && !name.empty?
      q = q.where(status: status) unless status.nil?
      q = q.where(is_healthy: is_healthy) unless is_healthy.nil?
      total = q.count
      q = q.order(id: :desc)
      if page_num && page_size && page_num.positive? && page_size.positive?
        q = q.offset((page_num - 1) * page_size).limit(page_size)
      end
      [q.map { |p| proxy_row(p) }, total]
    end

    def find_by_id(id)
      proxy_row(require_owned(BizProxy, id))
    end

    # 创建代理。对齐 NestJS create（写路径：MySQL → Redis → INCR → PUBLISH）
    def create(dto)
      validate_references(dto)
      now = Time.now.utc
      attrs = {
        name: dto['name'], url: dto['url'],
        base_weight: dto['baseWeight'], tier: dto['tier'],
        create_time: now, update_time: now
      }.reject { |_, v| v.nil? }
      tc = ProxyPoolCore.sanitize_transport_config(dto['transportConfig'])
      attrs[:transport_config] = tc.nil? ? nil : JSON.generate(tc)
      attrs.merge!(normalize_expiry_params(dto))
      proxy = BizProxy.new(attrs)
      proxy.save!
      sync_single_proxy_to_redis(proxy.id)
      publish_config_changed
      proxy_row(proxy)
    end

    # 批量创建代理。对齐 NestJS createMany
    def create_many(items)
      return { 'created' => 0, 'failed' => 0, 'createdIds' => [], 'errors' => [] } if items.nil? || items.empty?

      valid, errors = ProxyPoolCore.validate_batch_urls(items)
      return { 'created' => 0, 'failed' => errors.length, 'createdIds' => [], 'errors' => errors } if valid.empty?

      now = Time.now.utc
      created_ids = []
      valid.each do |item|
        p = BizProxy.new(name: item['name'], url: item['url'], create_time: now, update_time: now)
        p.save!
        created_ids << p.id
      end
      # 增量写入新代理配置（不清理已有数据）
      redis.pipelined do |pipe|
        created_ids.each do |id|
          config = build_static_config_for(id)
          pipe.hset(ProxyRedisKeys::CONFIGS, id.to_s, JSON.generate(config)) if config
        end
      end
      publish_config_changed
      { 'created' => created_ids.length, 'failed' => errors.length, 'createdIds' => created_ids, 'errors' => errors }
    end

    # 更新代理。对齐 NestJS update
    def update(id, dto)
      require_owned(BizProxy, id)
      validate_references(dto)
      attrs = { update_time: Time.now.utc }
      attrs[:name] = dto['name'] unless dto['name'].nil?
      attrs[:url] = dto['url'] unless dto['url'].nil?
      attrs[:status] = dto['status'] unless dto['status'].nil?
      attrs[:base_weight] = dto['baseWeight'] unless dto['baseWeight'].nil?
      attrs[:tier] = dto['tier'] unless dto['tier'].nil?
      unless dto['transportConfig'].nil?
        tc = ProxyPoolCore.sanitize_transport_config(dto['transportConfig'])
        attrs[:transport_config] = tc.nil? ? nil : JSON.generate(tc)
      end
      attrs.merge!(normalize_expiry_params(dto))
      BizProxy.where(id: id).update_all(attrs)
      sync_single_proxy_to_redis(id)
      publish_config_changed
      find_by_id(id)
    end

    # 删除代理（同时删关联 + Redis HDEL，分组写锁保护）。对齐 NestJS delete
    def delete(id)
      with_group_write_lock do
        require_owned(BizProxy, id)
        BizProxyGroupRel.where(proxy_id: id).delete_all
        BizProxy.where(id: id).delete_all
        redis.hdel(ProxyRedisKeys::CONFIGS, id.to_s)
        publish_config_changed
      end
    end

    # 批量删除代理。对齐 NestJS deleteMany
    def delete_many(ids)
      list = ids.map(&:to_i).select(&:positive?)
      return if list.empty?

      with_group_write_lock do
        require_proxy_ids(list)
        BizProxyGroupRel.where(proxy_id: list).delete_all
        BizProxy.where(id: list).delete_all
        redis.pipelined do |pipe|
          list.each { |id| pipe.hdel(ProxyRedisKeys::CONFIGS, id.to_s) }
        end
        publish_config_changed
      end
    end

    # ========== 分组管理 ==========

    def find_all_groups
      BizProxyGroup.order(sort: :asc, id: :asc).map { |g| group_row(g) }
    end

    # 创建分组。对齐 NestJS createGroup
    def create_group(dto)
      validate_references(dto)
      now = Time.now.utc
      attrs = {
        name: dto['name'], description: dto['description'],
        status: dto['status'], sort: dto['sort'],
        create_time: now, update_time: now
      }.reject { |_, v| v.nil? }
      tc = ProxyPoolCore.sanitize_transport_config(dto['transportConfig'])
      attrs[:transport_config] = tc.nil? ? nil : JSON.generate(tc)
      group = BizProxyGroup.new(attrs)
      group.save!
      group_cache = ProxyPoolCore.build_group_config(group, tc)
      redis.hset(ProxyRedisKeys::GROUPS, group.id.to_s, JSON.generate(group_cache))
      publish_config_changed
      group_row(group)
    end

    # 更新分组。对齐 NestJS updateGroup
    def update_group(id, dto)
      require_owned(BizProxyGroup, id)
      validate_references(dto)
      attrs = { update_time: Time.now.utc }
      attrs[:name] = dto['name'] unless dto['name'].nil?
      attrs[:description] = dto['description'] unless dto['description'].nil?
      attrs[:status] = dto['status'] unless dto['status'].nil?
      attrs[:sort] = dto['sort'] unless dto['sort'].nil?
      unless dto['transportConfig'].nil?
        tc = ProxyPoolCore.sanitize_transport_config(dto['transportConfig'])
        attrs[:transport_config] = tc.nil? ? nil : JSON.generate(tc)
      end
      BizProxyGroup.where(id: id).update_all(attrs)
      group = BizProxyGroup.where(id: id).first
      if group
        group_cache = ProxyPoolCore.build_group_config(group, parse_json(group.transport_config))
        redis.hset(ProxyRedisKeys::GROUPS, id.to_s, JSON.generate(group_cache))
      end
      publish_config_changed
    end

    # 删除分组（同时删关联 + 更新受影响代理 groupIds，分组写锁保护）。对齐 NestJS deleteGroup
    def delete_group(id)
      with_group_write_lock do
        require_owned(BizProxyGroup, id)
        affected = BizProxyGroupRel.where(group_id: id).pluck(:proxy_id)
        BizProxyGroupRel.where(group_id: id).delete_all
        BizProxyGroup.where(id: id).delete_all
        redis.pipelined do |pipe|
          pipe.hdel(ProxyRedisKeys::GROUPS, id.to_s)
          pipe.del(ProxyRedisKeys.group_members(id))
        end
        # 受影响代理的 groupIds 从 configs 中剔除该分组
        affected.each { |pid| sync_single_proxy_to_redis(pid) }
        publish_config_changed
      end
    end

    def get_proxy_group_ids(proxy_id)
      require_owned(BizProxy, proxy_id)
      BizProxyGroupRel.where(proxy_id: proxy_id).pluck(:group_id)
    end

    def get_proxies_group_ids(proxy_ids)
      return {} if proxy_ids.nil? || proxy_ids.empty?
      require_proxy_ids(proxy_ids)

      map = {}
      BizProxyGroupRel.where(proxy_id: proxy_ids).each do |rel|
        (map[rel.proxy_id] ||= []) << rel.group_id
      end
      map
    end

    # 设置代理的分组（先删后加 + 校验 + Redis SREM/SADD，分组写锁保护）。对齐 NestJS setProxyGroups
    def set_proxy_groups(proxy_id, group_ids)
      with_group_write_lock do
        require_owned(BizProxy, proxy_id)

        old_ids = BizProxyGroupRel.where(proxy_id: proxy_id).pluck(:group_id)
        unique_ids = group_ids.map(&:to_i).uniq
        unless unique_ids.empty?
          existing = BizProxyGroup.where(id: unique_ids).pluck(:id)
          invalid = unique_ids - existing
          raise BizError.call('NOT_FOUND') unless invalid.empty?
        end

        BizProxyGroupRel.where(proxy_id: proxy_id).delete_all
        unless unique_ids.empty?
          now = Time.now.utc
          rows = unique_ids.map { |gid| { tenant_id: BizProxyGroupRel.current_tenant_id, proxy_id: proxy_id, group_id: gid, create_time: now, update_time: now } }
          BizProxyGroupRel.insert_all(rows)
        end

        removed = old_ids - unique_ids
        added = unique_ids - old_ids
        redis.pipelined do |pipe|
          removed.each { |gid| pipe.srem(ProxyRedisKeys.group_members(gid), proxy_id.to_s) }
          added.each { |gid| pipe.sadd(ProxyRedisKeys.group_members(gid), proxy_id.to_s) }
        end
        sync_single_proxy_to_redis(proxy_id)
        publish_config_changed
      end
    end

    def get_group_proxy_ids(group_id)
      require_owned(BizProxyGroup, group_id)
      BizProxyGroupRel.where(group_id: group_id).pluck(:proxy_id)
    end

    # ========== 传输层配置（全局默认）==========

    def get_transport_config
      row = BizProxyConfig.where(tenant_id: BizProxyConfig.current_tenant_id, config_key: TRANSPORT_CONFIG_KEY).first
      row && row.config_json ? parse_json(row.config_json) : {}
    end

    # 更新全局传输配置（partial merge + 清洗 nil + INCR/PUBLISH）。对齐 NestJS updateTransportConfig
    def update_transport_config(partial)
      validate_references('transportConfig' => partial)
      merged = get_transport_config.merge(partial.reject { |_, v| v.nil? })
      upsert_proxy_config(TRANSPORT_CONFIG_KEY, merged, '传输层配置')
      publish_config_changed
      merged
    end

    # ========== 健康检查配置 ==========

    def get_health_check_config
      row = BizProxyConfig.where(tenant_id: BizProxyConfig.current_tenant_id, config_key: HEALTH_CONFIG_KEY).first
      cfg = row && row.config_json ? parse_json(row.config_json) : {}
      { 'cronEnabled' => cfg.key?('cronEnabled') ? cfg['cronEnabled'] : true }
    end

    # 更新健康检查配置（partial merge + INCR/PUBLISH）。对齐 NestJS ProxyHealthService.updateConfig
    def update_health_check_config(partial)
      current = get_health_check_config
      current['cronEnabled'] = partial['cronEnabled'] unless partial['cronEnabled'].nil?
      upsert_proxy_config(HEALTH_CONFIG_KEY, current, '健康检查配置')
      publish_config_changed
      current
    end

    private

    def require_owned(model, id)
      model.where(id: id).first || raise(BizError.call('NOT_FOUND'))
    end

    def require_proxy_ids(ids)
      unique = ids.map(&:to_i).uniq
      raise BizError.call('NOT_FOUND') if BizProxy.where(id: unique).count != unique.length
    end

    def validate_references(dto)
      backup_id = dto['backupProxyId'].to_i
      require_owned(BizProxy, backup_id) if backup_id.positive?
      profile_id = (dto['transportConfig'] || {})['tlsFingerprintProfileId'].to_i
      TlsFingerprintService.find_by_id(profile_id) if profile_id.positive?
    end

    # 分组写锁：deleteGroup / setProxyGroups / delete(Many) 共享。对齐 NestJS withGroupWriteLock
    def with_group_write_lock
      token = CronLock.try_acquire(ProxyRedisKeys::GROUP_WRITE_LOCK, ProxyRedisKeys::GROUP_WRITE_LOCK_TTL_MS)
      raise ApiException.new('分组操作正在进行中，请稍后重试') if token.nil?

      begin
        yield
      ensure
        CronLock.release(ProxyRedisKeys::GROUP_WRITE_LOCK, token)
      end
    end

    # DTO 的 expiresAt 业务时区字符串 → UTC Time 存库（空串=清除到期，null 用于清空可空列）
    # 对齐 NestJS normalizeExpiryParams + parseBizTime
    def normalize_expiry_params(dto)
      out = {}
      unless dto['expiresAt'].nil?
        out[:expires_at] = dto['expiresAt'].to_s.empty? ? nil : parse_biz_time(dto['expiresAt'])
      end
      out[:fallback_mode] = dto['fallbackMode'] unless dto['fallbackMode'].nil?
      out[:backup_proxy_id] = dto['backupProxyId'] unless dto['backupProxyId'].nil?
      out[:expiry_warn_days] = dto['expiryWarnDays'] unless dto['expiryWarnDays'].nil?
      out
    end

    # 业务时区时间字符串 → UTC Time（对齐 NestJS parseBizTime）
    def parse_biz_time(str)
      zone = ActiveSupport::TimeZone[Env.biz_timezone] || ActiveSupport::TimeZone['UTC']
      zone.parse(str.to_s).utc
    end

    # 同步单个代理静态配置到 Redis configs Hash（含最新 groupIds）。对齐 NestJS syncSingleProxyToRedis
    def sync_single_proxy_to_redis(id)
      config = build_static_config_for(id)
      if config.nil?
        redis.hdel(ProxyRedisKeys::CONFIGS, id.to_s)
        return
      end
      redis.hset(ProxyRedisKeys::CONFIGS, id.to_s, JSON.generate(config))
    end

    # 从 DB 构建单个代理静态配置（含 groupIds + 解析 transport_config）
    def build_static_config_for(id)
      p = BizProxy.where(id: id).first
      return nil if p.nil?

      group_ids = BizProxyGroupRel.where(proxy_id: id).pluck(:group_id)
      ProxyPoolCore.build_static_config(p, group_ids, parse_json(p.transport_config))
    end

    # 全量代理静态配置 { id => config }（seed 用）
    def all_proxy_configs
      proxy_group_map = {}
      BizProxyGroupRel.all.each { |rel| (proxy_group_map[rel.proxy_id] ||= []) << rel.group_id }
      map = {}
      BizProxy.all.each do |p|
        map[p.id] = ProxyPoolCore.build_static_config(p, proxy_group_map[p.id] || [], parse_json(p.transport_config))
      end
      map
    end

    # 全量分组配置 { id => config }（seed 用）
    def all_group_configs
      map = {}
      BizProxyGroup.order(sort: :asc, id: :asc).each do |g|
        map[g.id] = ProxyPoolCore.build_group_config(g, parse_json(g.transport_config))
      end
      map
    end

    # 分组 → 代理ID集合（seed 用）
    def build_group_members_map
      map = {}
      BizProxyGroupRel.all.each { |rel| (map[rel.group_id] ||= []) << rel.proxy_id }
      map
    end

    # upsert biz_proxy_config（config_json 显式 JSON.generate）
    def upsert_proxy_config(key, json_val, description)
      now = Time.now.utc
      row = BizProxyConfig.where(tenant_id: BizProxyConfig.current_tenant_id, config_key: key).first
      if row
        BizProxyConfig.where(id: row.id).update_all(config_json: JSON.generate(json_val), update_time: now)
      else
        BizProxyConfig.new(
          config_key: key, config_value: '', description: description,
          config_json: JSON.generate(json_val), create_time: now, update_time: now
        ).save!
      end
    end

    # JSON 列解析（AR 读出可能是字符串或已解析 Hash，统一成 Hash/nil）
    def parse_json(val)
      return nil if val.nil?
      return val if val.is_a?(Hash) || val.is_a?(Array)

      JSON.parse(val.to_s)
    rescue JSON::ParserError => e
      warn e.full_message
      nil
    end

    def proxy_row(p)
      {
        'id' => p.id, 'tenantId' => p.tenant_id, 'name' => p.name, 'url' => p.url, 'status' => p.status,
        'isHealthy' => p.is_healthy, 'lastHealthCheck' => p.last_health_check,
        'healthCheckFailures' => p.health_check_failures,
        'totalRequests' => p.total_requests, 'successRequests' => p.success_requests,
        'avgLatencyMs' => p.avg_latency_ms, 'baseWeight' => p.base_weight, 'tier' => p.tier,
        'softConcurrencyLimit' => p.soft_concurrency_limit, 'hardConcurrencyLimit' => p.hard_concurrency_limit,
        'lastCapacityProbe' => p.last_capacity_probe, 'transportConfig' => parse_json(p.transport_config),
        'expiresAt' => p.expires_at, 'fallbackMode' => p.fallback_mode,
        'backupProxyId' => p.backup_proxy_id, 'expiryWarnDays' => p.expiry_warn_days,
        'createTime' => p.create_time, 'updateTime' => p.update_time,
        'createBy' => p.create_by, 'updateBy' => p.update_by, 'remark' => p.remark
      }
    end

    def group_row(g)
      {
        'id' => g.id, 'tenantId' => g.tenant_id, 'name' => g.name, 'description' => g.description,
        'status' => g.status, 'sort' => g.sort, 'transportConfig' => parse_json(g.transport_config),
        'createTime' => g.create_time, 'updateTime' => g.update_time,
        'createBy' => g.create_by, 'updateBy' => g.update_by, 'remark' => g.remark
      }
    end
  end
end
