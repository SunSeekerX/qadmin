package com.qadmin.modules.system.notify.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.notify.entity.NotifyTemplate;
import org.apache.ibatis.annotations.Mapper;

// 站内信模板 Mapper（@MapperScan 已扫 mapper 段）
@Mapper
public interface NotifyTemplateMapper extends BaseMapper<NotifyTemplate> {
}
