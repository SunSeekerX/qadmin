# biz_proxy_group_rel：代理-分组关联（程序拼，无外键）。逐字对齐 NestJS @Entity('biz_proxy_group_rel')
class BizProxyGroupRel < ApplicationRecord
  self.table_name = 'biz_proxy_group_rel'
  self.primary_key = 'id'
end
