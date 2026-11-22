require 'json'

# 代理池控制器（薄壳）。端点/权限串逐字对齐 NestJS ProxyPoolController（Controller 'proxy'）
# 读端点需登录；写端点需 biz:proxy:* 权限。固定路径在 routes.rb 中先于 :id 路由声明
# 含压测启停/任务列表/预设目标(stress-test) + TLS指纹CRUD/测试(tls-profiles) + ClickHouse统计(stats)。
# 压测 SSE 流（公开+ticket）单独走 ProxyStreamController(ActionController::Live)，不经本控制器的鉴权/日志 around_action
class ProxyController < ApplicationController
  before_action :authenticate!

  # GET proxy/init —— 页面初始化数据
  def init
    render_data(ProxyPoolService.init_data)
  end

  # GET proxy/route-stats —— 路由表状态（调试）
  def route_stats
    render_data(ProxyPoolService.route_stats)
  end

  # GET proxy/list —— 代理列表
  def list
    rows, total = ProxyPoolService.find_all(
      name: params[:name], status: int_or_nil(params[:status]),
      is_healthy: int_or_nil(params[:isHealthy]), group_id: int_or_nil(params[:groupId]),
      page_num: int_or_nil(params[:pageNum]), page_size: int_or_nil(params[:pageSize])
    )
    render_data({ 'rows' => rows, 'total' => total })
  end

  # DELETE proxy/batch/:ids —— 批量删除代理
  def delete_many
    require_permissions!('biz:proxy:remove')
    id_arr = params[:ids].to_s.split(',')
    ProxyPoolService.delete_many(id_arr)
    render_data({ 'message' => "已删除 #{id_arr.length} 个代理" })
  end

  # POST proxy/health-check/all —— 触发全部代理健康检查
  def health_check_all
    require_permissions!('biz:proxy:edit')
    started = ProxyHealthService.try_manual_check_all
    render_data({ 'started' => started, 'message' => started ? '健康检查完成' : '已有健康检查在进行中，请稍后重试' })
  end

  # POST proxy/batch-check —— 批量检查代理 URL（不需要先创建）
  def batch_check
    require_permissions!('biz:proxy:edit')
    urls = (body_json['urls'] || [])
    return render_data({ 'results' => [], 'truncated' => false, 'total' => 0, 'checked' => 0 }) unless urls.is_a?(Array) && !urls.empty?

    truncated = urls.length > 100
    sliced = urls.first(100)
    results = ProxyHealthService.check_proxy_urls(sliced)
    render_data({ 'results' => results, 'truncated' => truncated, 'total' => urls.length, 'checked' => sliced.length })
  end

  # ========== 压测（固定路径，须在 :id 前）==========

  # POST proxy/stress-test —— 启动压测任务
  def stress_test_start
    require_permissions!('biz:proxy:edit')
    raise ApiException.new('proxyId 必填', 400) if body_json['proxyId'].to_i <= 0

    render_data(ProxyStressService.start_task(body_json))
  end

  # POST proxy/stress-test/stop/:taskId —— 停止压测任务
  def stress_test_stop
    require_permissions!('biz:proxy:edit')
    ProxyStressService.stop_task(params[:taskId].to_s)
    render_data({ 'message' => '已停止' })
  end

  # GET proxy/stress-test/tasks —— 运行中任务列表
  def stress_test_tasks
    render_data(ProxyStressService.list_tasks)
  end

  # GET proxy/stress-test/targets —— 预设压测目标
  def stress_test_targets
    render_data(ProxyStressService.preset_targets)
  end

  # ========== ClickHouse 统计（固定路径，须在 :id 前；弱依赖，CH 不可用抛 503）==========

  # GET proxy/stats/dashboard —— 统计仪表盘（综合数据）
  def stats_dashboard
    render_data(ProxyStatsChService.query_dashboard(params[:timeRange].presence || '1h'))
  end

  # GET proxy/stats/switch-logs —— 切换日志（分页）
  def stats_switch_logs
    page_size = int_or_nil(params[:pageSize]) || 50
    page_num = int_or_nil(params[:pageNum]) || 1
    render_data(ProxyStatsChService.query_switch_logs(
                  proxy_id: int_or_nil(params[:proxyId]), switch_source: params[:switchSource],
                  context_key: params[:contextKey], limit: page_size, offset: (page_num - 1) * page_size
                ))
  end

  # ========== TLS 指纹配置（固定路径，须在 :id 前）==========

  # GET proxy/tls-profiles/list —— 配置列表
  def tls_profiles_list
    render_data({ 'rows' => TlsFingerprintService.find_all })
  end

  # GET proxy/tls-profiles/:id —— 配置详情
  def tls_profile_show
    render_data(TlsFingerprintService.find_by_id(params[:id].to_i))
  end

  # POST proxy/tls-profiles —— 创建配置
  def tls_profile_create
    require_permissions!('biz:proxy:add')
    validate! do |v|
      v.object_body!
      v.required(:name); v.string(:name)
    end
    profile = TlsFingerprintService.create(body_json)
    render_data({ 'id' => profile['id'], 'message' => '创建成功' })
  end

  # PUT proxy/tls-profiles/:id —— 更新配置
  def tls_profile_update
    require_permissions!('biz:proxy:edit')
    TlsFingerprintService.update(params[:id].to_i, body_json)
    render_data({ 'message' => '更新成功' })
  end

  # DELETE proxy/tls-profiles/:id —— 删除配置
  def tls_profile_destroy
    require_permissions!('biz:proxy:remove')
    TlsFingerprintService.remove(params[:id].to_i)
    render_data({ 'message' => '删除成功' })
  end

  # POST proxy/tls-profiles/test —— 测试配置
  def tls_profile_test
    require_permissions!('biz:proxy:edit')
    validate! do |v|
      v.object_body!
      v.required(:host); v.string(:host)
    end
    render_data(TlsFingerprintService.test_profile(body_json['host'], body_json['port'], body_json['profileId']))
  end

  # ========== 配置管理（固定路径）==========

  # GET proxy/config/health-check
  def get_health_check_config
    render_data(ProxyPoolService.get_health_check_config)
  end

  # PUT proxy/config/health-check
  def update_health_check_config
    require_permissions!('biz:proxy:edit')
    render_data(ProxyPoolService.update_health_check_config(body_json))
  end

  # GET proxy/config/transport
  def get_transport_config
    render_data(ProxyPoolService.get_transport_config)
  end

  # PUT proxy/config/transport
  def update_transport_config
    require_permissions!('biz:proxy:edit')
    render_data(ProxyPoolService.update_transport_config(body_json))
  end

  # ========== 分组管理（固定路径）==========

  # GET proxy/group/list
  def list_groups
    render_data({ 'rows' => ProxyPoolService.find_all_groups })
  end

  # POST proxy/group
  def create_group
    require_permissions!('biz:proxy:add')
    validate! do |v|
      v.object_body!
      v.required(:name); v.string(:name)
    end
    group = ProxyPoolService.create_group(body_json)
    render_data({ 'id' => group['id'], 'message' => '创建成功' })
  end

  # PUT proxy/group/:id
  def update_group
    require_permissions!('biz:proxy:edit')
    ProxyPoolService.update_group(params[:id].to_i, body_json)
    render_data({ 'message' => '更新成功' })
  end

  # DELETE proxy/group/:id
  def delete_group
    require_permissions!('biz:proxy:remove')
    ProxyPoolService.delete_group(params[:id].to_i)
    render_data({ 'message' => '删除成功' })
  end

  # POST proxy/groups/batch —— 批量获取代理的分组
  def proxies_groups
    proxy_ids = (body_json['proxyIds'] || []).map(&:to_i)
    render_data(ProxyPoolService.get_proxies_group_ids(proxy_ids))
  end

  # ========== :id 参数路由（须在所有固定路径之后声明）==========

  # GET proxy/:id —— 代理详情
  def show
    render_data(ProxyPoolService.find_by_id(params[:id].to_i))
  end

  # GET proxy/:id/context-stats —— per-context 运行态统计
  # Ruby 不承载流量、无 L1 内存路由表/滑动窗口，返回空 stats（仅 workerId），运行态统计记 knownGap
  def context_stats
    ProxyPoolService.find_by_id(params[:id].to_i)
    render_data({ 'workerId' => "ruby-#{ProxyPoolService.shard_id}", 'stats' => [] })
  end

  # GET proxy/:id/latency-trend —— 单代理延迟趋势（ClickHouse，弱依赖 503）
  def latency_trend
    render_data(ProxyStatsChService.query_latency_trend(params[:id].to_i, params[:timeRange].presence || '1h', params[:contextKey]))
  end

  # GET proxy/:id/context-history —— 单代理历史 Context 统计（ClickHouse，弱依赖 503）
  def context_history
    render_data(ProxyStatsChService.query_context_history(params[:id].to_i, params[:timeRange].presence || '1h'))
  end

  # POST proxy —— 创建代理
  def create
    require_permissions!('biz:proxy:add')
    validate! do |v|
      v.object_body!
      v.required(:name); v.string(:name)
      v.required(:url); v.string(:url)
    end
    proxy = ProxyPoolService.create(body_json)
    render_data({ 'id' => proxy['id'], 'message' => '创建成功' })
  end

  # POST proxy/batch —— 批量创建代理
  def create_many
    require_permissions!('biz:proxy:add')
    result = ProxyPoolService.create_many(body_json['items'] || [])
    msg = result['failed'].positive? ? "已创建 #{result['created']} 个，失败 #{result['failed']} 个" : "已创建 #{result['created']} 个代理"
    render_data(result.merge('message' => msg))
  end

  # PUT proxy/:id —— 更新代理
  def update
    require_permissions!('biz:proxy:edit')
    ProxyPoolService.update(params[:id].to_i, body_json)
    render_data({ 'message' => '更新成功' })
  end

  # DELETE proxy/:id —— 删除代理
  def destroy
    require_permissions!('biz:proxy:remove')
    ProxyPoolService.delete(params[:id].to_i)
    render_data({ 'message' => '删除成功' })
  end

  # POST proxy/:id/health-check —— 健康检查单个代理
  def health_check
    require_permissions!('biz:proxy:edit')
    render_data(ProxyHealthService.check_proxy_by_id(params[:id].to_i))
  end

  # POST proxy/:id/quality-check —— 代理质量检测（出口IP + 上游可达性评分）
  def quality_check
    require_permissions!('biz:proxy:edit')
    render_data(ProxyHealthService.check_proxy_quality(params[:id].to_i))
  end

  # GET proxy/:id/health-history —— 健康检查历史
  def health_history
    render_data(ProxyHealthService.get_health_history(params[:id].to_i))
  end

  # DELETE proxy/:id/health-history —— 清除健康检查历史
  def clear_health_history
    require_permissions!('biz:proxy:remove')
    ProxyHealthService.clear_health_history(params[:id].to_i)
    render_data({ 'message' => '已清除' })
  end

  # GET proxy/:id/groups —— 获取代理的分组
  def proxy_groups
    render_data({ 'groupIds' => ProxyPoolService.get_proxy_group_ids(params[:id].to_i) })
  end

  # PUT proxy/:id/groups —— 设置代理的分组
  def set_proxy_groups
    require_permissions!('biz:proxy:edit')
    ProxyPoolService.set_proxy_groups(params[:id].to_i, body_json['groupIds'] || [])
    render_data({ 'message' => '设置成功' })
  end

  private

  def int_or_nil(v)
    return nil if v.nil? || v.to_s.empty?

    v.to_i
  end

  # 解析 JSON body（POST/PUT）：Rails 已将 JSON body 解析进 request_parameters，原始流已被消费
  def body_json
    @body_json ||= request.request_parameters
  end
end
