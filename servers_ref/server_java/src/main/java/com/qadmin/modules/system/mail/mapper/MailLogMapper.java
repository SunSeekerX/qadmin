package com.qadmin.modules.system.mail.mapper;

import com.baomidou.mybatisplus.core.mapper.BaseMapper;
import com.qadmin.modules.system.mail.entity.MailLog;
import org.apache.ibatis.annotations.Mapper;

// 邮件发送日志 Mapper（@MapperScan 已扫 mapper 段）
@Mapper
public interface MailLogMapper extends BaseMapper<MailLog> {
}
