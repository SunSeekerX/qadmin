# API 日志服务：访问日志(api_access_log) + 错误日志(api_error_log) 写入/查询/清理
# 逐行对齐 NestJS ApiLogService。写入为热路径 fire-and-forget（调用方吞错打堆栈）
class ApiLogService
  class << self
    def conn = ActiveRecord::Base.connection

    # 写访问日志（热路径，调用方 fire-and-forget）
    def add_access_log(attrs)
      InfraApiAccessLog.new(attrs).save!
    end

    # 写错误日志（热路径，调用方 fire-and-forget）
    def add_error_log(attrs)
      InfraApiErrorLog.new(attrs).save!
    end

    # 访问日志分页：requestUrl 模糊、userId 精确、createTime 范围，ORDER BY id DESC
    def access_list(request_url: nil, user_id: nil, begin_time: nil, end_time: nil, offset: 0, limit: 0)
      q = InfraApiAccessLog.all
      q = q.where('request_url LIKE ?', "%#{request_url}%") if request_url && !request_url.empty?
      q = q.where(user_id: user_id.to_i) if user_id && !user_id.to_s.empty?
      q = q.where('create_time >= ?', begin_time) if begin_time && !begin_time.to_s.empty?
      q = q.where('create_time <= ?', end_time) if end_time && !end_time.to_s.empty?
      total = q.count
      q = q.order(id: :desc)
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| access_row(r) }, total]
    end

    # 错误日志分页：requestUrl 模糊、processStatus 精确，ORDER BY id DESC
    def error_list(request_url: nil, process_status: nil, offset: 0, limit: 0)
      q = InfraApiErrorLog.all
      q = q.where('request_url LIKE ?', "%#{request_url}%") if request_url && !request_url.empty?
      q = q.where(process_status: process_status) if process_status && !process_status.to_s.empty?
      total = q.count
      q = q.order(id: :desc)
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| error_row(r) }, total]
    end

    # 更新错误日志处理状态（1已处理 2已忽略）
    def update_error_process(id, process_status)
      exist = InfraApiErrorLog.where(id: id.to_i).first
      raise ApiException.new('错误日志不存在') if exist.nil?

      InfraApiErrorLog.where(id: id.to_i).update_all(process_status: process_status)
    end

    # 清空访问日志
    def clean_access
      InfraApiAccessLog.delete_all
    end

    # 删除某时间点之前的访问日志，分批 LIMIT 1000，返回删除条数
    def clean_access_before(cutoff)
      delete_before('api_access_log', cutoff)
    end

    # 删除某时间点之前的错误日志，分批 LIMIT 1000，返回删除条数
    def clean_error_before(cutoff)
      delete_before('api_error_log', cutoff)
    end

    private

    # 分批删除过期日志：单批 1000 条循环到无更多。table 为内部常量表名，非用户输入
    def delete_before(table, cutoff)
      total = 0
      loop do
        affected = RawSql.delete("DELETE FROM `#{table}` WHERE create_time < ? LIMIT 1000", [cutoff])
        total += affected
        break if affected < 1000
      end
      total
    end

    def access_row(r)
      {
        'id' => r.id, 'userId' => r.user_id, 'requestMethod' => r.request_method,
        'requestUrl' => r.request_url, 'requestParams' => r.request_params, 'userIp' => r.user_ip,
        'userAgent' => r.user_agent, 'status' => r.status, 'resultCode' => r.result_code,
        'resultMsg' => r.result_msg, 'duration' => r.duration, 'createTime' => r.create_time
      }
    end

    def error_row(r)
      {
        'id' => r.id, 'userId' => r.user_id, 'requestMethod' => r.request_method,
        'requestUrl' => r.request_url, 'requestParams' => r.request_params, 'userIp' => r.user_ip,
        'userAgent' => r.user_agent, 'exceptionName' => r.exception_name,
        'exceptionMessage' => r.exception_message, 'exceptionStackTrace' => r.exception_stack_trace,
        'processStatus' => r.process_status, 'createTime' => r.create_time
      }
    end
  end
end
