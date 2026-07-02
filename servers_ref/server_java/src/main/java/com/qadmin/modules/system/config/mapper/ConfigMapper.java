package com.qadmin.modules.system.config.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.config.entity.Config;
import org.apache.ibatis.annotations.Mapper;

// 参数配置 Mapper（@MapperScan 已扫 mapper 段）
@Mapper
public interface ConfigMapper extends BaseMapper<Config> {
}
