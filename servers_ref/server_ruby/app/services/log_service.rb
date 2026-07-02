# 审计日志查询服务：操作日志(mon_oper_log) + 登录日志(mon_logininfor) 分页/删除/清空
# 逐行对齐 NestJS LogService 查询管理部分。登录日志写入在 login 切片，此处只做查询管理
class LogService
  class << self
    # ========== 操作日志 ==========

    # 分页：title/operName 模糊，businessType 精确，status truthy 时精确，operTime 范围；ORDER BY oper_time DESC
    def oper_log_list(title: nil, oper_name: nil, business_type: nil, status: nil,
                      begin_time: nil, end_time: nil, order_by_column: nil, is_asc: nil, offset: 0, limit: 0)
      q = MonOperLog.all
      q = q.where('title LIKE ?', "%#{title}%") if title && !title.empty?
      q = q.where('oper_name LIKE ?', "%#{oper_name}%") if oper_name && !oper_name.empty?
      q = q.where(business_type: business_type) if business_type && !business_type.to_s.empty?
      q = q.where(status: status) if status && !status.to_s.empty?
      q = q.where('oper_time >= ?', begin_time) if begin_time && !begin_time.to_s.empty?
      q = q.where('oper_time <= ?', end_time) if end_time && !end_time.to_s.empty?
      q = apply_order(q, order_by_column, is_asc, 'oper_time')
      total = q.count
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| oper_log_row(r) }, total]
    end

    def delete_oper_log(oper_id_arr)
      ids = oper_id_arr.map(&:to_i).select(&:positive?)
      MonOperLog.where(oper_id: ids).delete_all unless ids.empty?
    end

    def clean_oper_log
      MonOperLog.delete_all
    end

    # ========== 登录日志 ==========

    # 分页：ipaddr/userName 模糊，status truthy 时精确，loginTime 范围
    def logininfor_list(ipaddr: nil, user_name: nil, status: nil,
                        begin_time: nil, end_time: nil, order_by_column: nil, is_asc: nil, offset: 0, limit: 0)
      q = MonLogininfor.all
      q = q.where('ipaddr LIKE ?', "%#{ipaddr}%") if ipaddr && !ipaddr.empty?
      q = q.where('user_name LIKE ?', "%#{user_name}%") if user_name && !user_name.empty?
      q = q.where(status: status) if status && !status.to_s.empty?
      q = q.where('login_time >= ?', begin_time) if begin_time && !begin_time.to_s.empty?
      q = q.where('login_time <= ?', end_time) if end_time && !end_time.to_s.empty?
      q = apply_order(q, order_by_column, is_asc, 'info_id', default_dir: :desc)
      total = q.count
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| logininfor_row(r) }, total]
    end

    def delete_logininfor(info_id_arr)
      ids = info_id_arr.map(&:to_i).select(&:positive?)
      MonLogininfor.where(info_id: ids).delete_all unless ids.empty?
    end

    def clean_logininfor
      MonLogininfor.delete_all
    end

    private

    # 前端排序：orderByColumn 指定列，isAsc='descending' 降序否则升序；否则按默认列默认方向
    def apply_order(q, order_by_column, is_asc, default_col, default_dir: :desc)
      if order_by_column && !order_by_column.to_s.empty?
        dir = is_asc.to_s == 'descending' ? :desc : :asc
        q.order(order_by_column.to_s.underscore => dir)
      else
        q.order(default_col => default_dir)
      end
    end

    def oper_log_row(r)
      {
        'operId' => r.oper_id, 'title' => r.title, 'businessType' => r.business_type, 'method' => r.method,
        'requestMethod' => r.request_method, 'operatorType' => r.operator_type, 'operName' => r.oper_name,
        'deptName' => r.dept_name, 'operUrl' => r.oper_url, 'operIp' => r.oper_ip, 'operLocation' => r.oper_location,
        'operParam' => r.oper_param, 'jsonResult' => r.json_result, 'status' => r.status,
        'errorMsg' => r.errorMsg, 'operTime' => r.oper_time
      }
    end

    def logininfor_row(r)
      {
        'infoId' => r.info_id, 'userName' => r.user_name, 'ipaddr' => r.ipaddr, 'loginLocation' => r.login_location,
        'browser' => r.browser, 'os' => r.os, 'status' => r.status, 'msg' => r.msg, 'loginTime' => r.login_time,
        'riskScore' => r.risk_score, 'riskDetail' => r.risk_detail
      }
    end
  end
end
