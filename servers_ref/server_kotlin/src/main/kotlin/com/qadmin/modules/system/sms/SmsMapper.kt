package com.qadmin.modules.system.sms

import com.baomidou.mybatisplus.core.mapper.BaseMapper
import org.apache.ibatis.annotations.Mapper

@Mapper
interface SmsChannelMapper : BaseMapper<SmsChannelEntity>

@Mapper
interface SmsTemplateMapper : BaseMapper<SmsTemplateEntity>

@Mapper
interface SmsLogMapper : BaseMapper<SmsLogEntity>
