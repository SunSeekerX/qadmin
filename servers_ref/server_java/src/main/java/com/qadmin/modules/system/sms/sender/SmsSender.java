package com.qadmin.modules.system.sms.sender;

import java.util.Map;

import com.qadmin.modules.system.sms.entity.SmsChannel;

// 短信发送器抽象（等价芋道 SmsClient，对齐 NestJS SmsSender）
// 扩展新渠道：实现本接口并在 SmsSenderFactory.create 注册即可
public interface SmsSender {

  SmsSendResult send(SmsChannel channel, String mobile, String content, String apiTemplateId, Map<String, Object> params);
}
