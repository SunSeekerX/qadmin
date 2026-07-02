require 'json'

# 请求级租户上下文（线程局部），端口 NestJS common/tenant_context.ts(ALS)
# 鉴权后由 ApplicationController 回填 tenant_id；service 内按需读取拼过滤
# 多租户关闭(TENANT_ENABLE=false)时全部归系统租户 0，不做隔离
module TenantContext
  module_function

  KEY = :qadmin_tenant_ctx

  def store = Thread.current[KEY]

  # 建立上下文执行（鉴权后包裹整条请求）
  def run(tenant_id)
    prev = Thread.current[KEY]
    Thread.current[KEY] = { tenant_id: tenant_id, ignore: false }
    yield
  ensure
    Thread.current[KEY] = prev
  end

  # 忽略租户过滤执行（跨租户探测/鉴权回源），保留原 tenant_id
  def run_ignore
    prev = Thread.current[KEY]
    Thread.current[KEY] = { tenant_id: prev && prev[:tenant_id], ignore: true }
    yield
  ensure
    Thread.current[KEY] = prev
  end

  def enabled? = Env.tenant_enable?

  def tenant_id = store && store[:tenant_id]

  def ignore? = !!(store && store[:ignore])

  def required_tenant_id
    s = store
    raise '租户上下文不存在租户编号' if s.nil? || s[:tenant_id].nil?

    s[:tenant_id]
  end

  # 当前是否需要按租户过滤（开启 + 未忽略 + 有 tenant_id）
  def filter? = enabled? && !ignore? && !tenant_id.nil?

  # 给 AR relation 追加租户过滤（filter? 为假时原样返回）
  def scope(relation, column: :tenant_id)
    filter? ? relation.where(column => tenant_id) : relation
  end
end
