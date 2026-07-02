# biz_nav_website：导航网站（全局表）。逐字对齐 NestJS @Entity('biz_nav_website')
# 注意：分类外键列名是 camelCase `categoryId`（init.sql 原样），AR 按字面列名映射
class BizWebsite < ApplicationRecord
  self.table_name = 'biz_nav_website'
  self.primary_key = 'id'
end
