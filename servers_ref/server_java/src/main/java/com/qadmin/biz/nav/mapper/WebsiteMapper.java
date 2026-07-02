package com.qadmin.biz.nav.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.biz.nav.entity.Website;
import org.apache.ibatis.annotations.Mapper;

// 导航网站 Mapper（@MapperScan 已扫 mapper 段）
@Mapper
public interface WebsiteMapper extends BaseMapper<Website> {
}
