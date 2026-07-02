package com.qadmin.biz.nav.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.biz.nav.entity.Category;
import org.apache.ibatis.annotations.Mapper;

// 导航分类 Mapper（@MapperScan 已扫 mapper 段）
@Mapper
public interface CategoryMapper extends BaseMapper<Category> {
}
