require 'json'

# Worker 集群只读聚合（跨语言协同契约 qadmin:workers）。逐行对齐 NestJS MonWorkerRegistryService 只读部分
# 注册/心跳/快照写入在 WorkerRegistry（login 切片已建，不重建），此处只做查询聚合
class WorkerQueryService
  class << self
    def redis = RedisConn.conn

    # 在线 worker id 列表：心跳存在判定 + 惰性清理过期注册项
    def online_workers
      all = redis.hgetall(RedisKeys::WORKERS)
      wids = all.keys
      return [] if wids.empty?

      exists = redis.pipelined { |p| wids.each { |wid| p.exists(RedisKeys.worker_heartbeat(wid)) } }
      result = []
      wids.each_with_index do |wid, i|
        if exists[i].to_i == 1
          result << wid
        else
          redis.hdel(RedisKeys::WORKERS, wid) # 惰性清理
        end
      end
      result
    end

    # worker 列表（仅在线）。Redis 反序列化是系统边界，防损坏/跨语言格式不一致 JSON
    def worker_list
      all = redis.hgetall(RedisKeys::WORKERS)
      online = online_workers.to_set
      all.filter_map do |wid, json|
        next unless online.include?(wid)

        begin
          info = JSON.parse(json)
          { 'id' => wid, 'lang' => info['lang'], 'pid' => info['pid'], 'hostname' => info['hostname'], 'startedAt' => info['startedAt'] }
        rescue JSON::ParserError => e
          warn e.full_message
          nil
        end
      end
    end

    # 聚合所有在线 worker 的 process 快照 → { workers, metrics, slots }
    def all_worker_metrics
      workers = worker_list
      return { 'workers' => [], 'metrics' => {}, 'slots' => {} } if workers.empty?

      snapshots = redis.pipelined { |p| workers.each { |w| p.get(RedisKeys.worker_snapshot(w['id'], 'process')) } }
      metrics = {}
      slots = {}
      out_workers = []
      workers.each_with_index do |w, i|
        wid = w['id']
        raw = snapshots[i]
        parsed = nil
        begin
          parsed = raw && !raw.empty? ? JSON.parse(raw) : nil
        rescue JSON::ParserError => e
          warn e.full_message
        end
        metrics[wid] = parsed
        out_workers << w.merge('hasMetrics' => !parsed.nil?, 'hasSlots' => false)
        slots[wid] = { 'totalConcurrent' => 0, 'totalWaiting' => 0 }
      end
      { 'workers' => out_workers, 'metrics' => metrics, 'slots' => slots }
    end
  end
end
