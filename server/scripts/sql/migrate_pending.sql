-- 待执行迁移，发布后清空保留空壳（约定引自同源 llysc）
-- 经 mysql CLI 导入时强制连接字符集，防止回退 latin1 导致中文 double-encode（与 init.sql 一致）
SET NAMES utf8mb4;
