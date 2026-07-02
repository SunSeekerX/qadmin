# biz_nav_category：导航分类（全局表，无 tenant_id）。逐字对齐 NestJS @Entity('biz_nav_category')
# 无 association / 无 ORM 关系 / 无外键，分类与网站关联由程序拼
class BizCategory < ApplicationRecord
  self.table_name = 'biz_nav_category'
  self.primary_key = 'id'
end
