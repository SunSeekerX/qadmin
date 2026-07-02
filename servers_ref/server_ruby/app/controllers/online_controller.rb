# 在线用户控制器（薄壳）。端点/权限串逐字对齐 NestJS OnlineController
class OnlineController < ApplicationController
  before_action :authenticate!

  # GET monitor/online/list —— 查询在线用户
  def list
    require_permissions!('monitor:online:query')
    rows, total = OnlineService.online(ipaddr: params[:ipaddr], user_name: params[:userName])
    render_page(rows, total)
  end

  # DELETE monitor/online/:tokenKey —— 强退（tokenKey 是 online key 字符串）
  def force_logout
    require_permissions!('monitor:online:forceLogout')
    OnlineService.force_logout(params[:tokenKey])
    render_ok
  end
end
