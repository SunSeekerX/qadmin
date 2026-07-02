package com.qadmin.modules.system.sms.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.sms.entity.SmsTemplate;
import org.apache.ibatis.annotations.Mapper;

// 短信模板 Mapper（@MapperScan 已扫 mapper 段）
@Mapper
public interface SmsTemplateMapper extends BaseMapper<SmsTemplate> {
}
