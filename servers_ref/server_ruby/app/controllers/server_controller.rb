# 服务监控控制器（薄壳）。端点/权限串逐字对齐 NestJS MonServerController
class ServerController < ApplicationController
  before_action :authenticate!

  # GET monitor/server —— 服务器 CPU/内存/磁盘/系统/进程信息
  def data
    require_permissions!('monitor:server:query')
    render_data({
      'cpu' => ServerService.get_cpu,
      'mem' => ServerService.get_mem,
      'sys' => ServerService.get_sys,
      'sysFiles' => ServerService.get_sys_files,
      'node' => ServerService.get_node
    })
  end
end
