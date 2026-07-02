package com.qadmin.modules.system.sms.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.sms.entity.SmsChannel;
import org.apache.ibatis.annotations.Mapper;

// 短信渠道 Mapper（@MapperScan 已扫 mapper 段）
@Mapper
public interface SmsChannelMapper extends BaseMapper<SmsChannel> {
}
