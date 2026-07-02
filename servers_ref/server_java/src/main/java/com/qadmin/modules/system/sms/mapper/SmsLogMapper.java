package com.qadmin.modules.system.sms.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.sms.entity.SmsLog;
import org.apache.ibatis.annotations.Mapper;

// 短信发送日志 Mapper（@MapperScan 已扫 mapper 段）
@Mapper
public interface SmsLogMapper extends BaseMapper<SmsLog> {
}
