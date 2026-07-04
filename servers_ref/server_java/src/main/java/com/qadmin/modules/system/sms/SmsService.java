package com.qadmin.modules.system.sms;

import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.util.List;
import java.util.Map;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.metadata.IPage;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.common.ApiException;
import com.qadmin.common.PageTable;
import com.qadmin.modules.system.sms.dto.SmsDto;
import com.qadmin.modules.system.sms.entity.SmsChannel;
import com.qadmin.modules.system.sms.entity.SmsLog;
import com.qadmin.modules.system.sms.entity.SmsTemplate;
import com.qadmin.modules.system.sms.mapper.SmsChannelMapper;
import com.qadmin.modules.system.sms.mapper.SmsLogMapper;
import com.qadmin.modules.system.sms.mapper.SmsTemplateMapper;
import com.qadmin.modules.system.sms.sender.SmsSendResult;
import com.qadmin.modules.system.sms.sender.SmsSenderFactory;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.stereotype.Service;

// 短信领域服务（对齐 NestJS sms.service.ts）。sms 表非租户表，CRUD 不涉及 tenant_id
@Service
public class SmsService {

  private static final Logger log = LoggerFactory.getLogger(SmsService.class);
  private static final Pattern PLACEHOLDER = Pattern.compile("\\{(\\w+)\\}");

  private final SmsChannelMapper channelMapper;
  private final SmsTemplateMapper templateMapper;
  private final SmsLogMapper smsLogMapper;
  private final SmsSenderFactory senderFactory;
  private final ObjectMapper mapper;

  public SmsService(SmsChannelMapper channelMapper, SmsTemplateMapper templateMapper, SmsLogMapper smsLogMapper,
                    SmsSenderFactory senderFactory, ObjectMapper mapper) {
    this.channelMapper = channelMapper;
    this.templateMapper = templateMapper;
    this.smsLogMapper = smsLogMapper;
    this.senderFactory = senderFactory;
    this.mapper = mapper;
  }

  // 渲染 {param} 占位（对齐 NestJS render，缺失的 key 原样保留）
  private String render(String content, Map<String, Object> params) {
    if (params == null) return content;
    Matcher m = PLACEHOLDER.matcher(content);
    StringBuilder sb = new StringBuilder();
    while (m.find()) {
      Object v = params.get(m.group(1));
      m.appendReplacement(sb, Matcher.quoteReplacement(v != null ? String.valueOf(v) : m.group(0)));
    }
    m.appendTail(sb);
    return sb.toString();
  }

  // 按模板编码发短信，落发送日志，返回结果（供登录验证码等业务调用，对齐 sendSms）
  public SmsSendResult sendSms(String mobile, String templateCode, Map<String, Object> params) {
    SmsTemplate template = templateMapper.selectOne(
        new QueryWrapper<SmsTemplate>().eq("code", templateCode).eq("status", "0").last("LIMIT 1"));
    if (template == null) throw new ApiException("短信模板不存在或已停用");
    SmsChannel channel = channelMapper.selectOne(
        new QueryWrapper<SmsChannel>().eq("id", template.getChannelId()).eq("status", "0").last("LIMIT 1"));
    if (channel == null) throw new ApiException("短信渠道不存在或已停用");
    String content = render(template.getContent(), params);

    SmsLog smsLog = new SmsLog();
    smsLog.setChannelId(channel.getId());
    smsLog.setTemplateId(template.getId());
    smsLog.setTemplateCode(templateCode);
    smsLog.setMobile(mobile);
    smsLog.setContent(content);
    smsLog.setParams(params != null ? writeJson(params) : null);
    smsLog.setCreateTime(LocalDateTime.now(ZoneOffset.UTC));

    SmsSendResult result;
    try {
      result = senderFactory.create(channel.getCode()).send(channel, mobile, content, template.getApiTemplateId(), params != null ? params : Map.of());
    } catch (Exception e) {
      log.error("[SMS] 发送异常 templateCode={} mobile={}", templateCode, mobile, e);
      result = SmsSendResult.fail(String.valueOf(e.getMessage()));
    }
    smsLog.setSendStatus(result.isSuccess() ? "1" : "2");
    String err = result.getError() == null ? "" : result.getError();
    smsLog.setErrorMsg(err.length() > 512 ? err.substring(0, 512) : err);
    smsLogMapper.insert(smsLog);
    return result;
  }

  // ========== 渠道 ==========

  // 新增渠道（对齐 addChannel）
  public void addChannel(SmsDto.ReqAddSmsChannel dto) {
    SmsChannel channel = new SmsChannel();
    channel.setSignature(dto.getSignature());
    channel.setCode(dto.getCode());
    channel.setApiUrl(dto.getApiUrl());
    channel.setApiKey(dto.getApiKey());
    channel.setApiSecret(dto.getApiSecret());
    channel.setStatus(dto.getStatus());
    channel.setRemark(dto.getRemark());
    // createTime/updateTime/createBy/updateBy/version 由 MetaObjectHandler 自动填充
    channelMapper.insert(channel);
  }

  // 编辑渠道（对齐 updateChannel，存在性校验）
  public void updateChannel(SmsDto.ReqUpdateSmsChannel dto) {
    SmsChannel exist = channelMapper.selectById(dto.getId());
    if (exist == null) throw new ApiException("渠道不存在");
    SmsChannel channel = new SmsChannel();
    channel.setId(dto.getId());
    channel.setSignature(dto.getSignature());
    channel.setCode(dto.getCode());
    channel.setApiUrl(dto.getApiUrl());
    // 编辑时若回传掩码占位或空，保留原密钥不覆盖（对齐 NestJS isMaskedOrEmpty）
    channel.setApiKey(com.qadmin.common.Sensitive.isMaskedOrEmpty(dto.getApiKey()) ? exist.getApiKey() : dto.getApiKey());
    channel.setApiSecret(com.qadmin.common.Sensitive.isMaskedOrEmpty(dto.getApiSecret()) ? exist.getApiSecret() : dto.getApiSecret());
    channel.setStatus(dto.getStatus());
    // updateTime/updateBy 由 MetaObjectHandler 自动填充
    channelMapper.updateById(channel);
  }

  // 删除渠道（物理删，批量，对齐 deleteChannel）
  public void deleteChannel(List<Integer> idArr) {
    if (idArr == null || idArr.isEmpty()) return;
    channelMapper.delete(new QueryWrapper<SmsChannel>().in("id", idArr));
  }

  // 分页查询渠道（对齐 channelList，create_time 升序）
  public PageTable channelList(SmsDto.ReqSmsChannelList query) {
    QueryWrapper<SmsChannel> qw = new QueryWrapper<>();
    if (query.getSignature() != null && !query.getSignature().isEmpty()) qw.like("signature", query.getSignature());
    if (query.getStatus() != null && !query.getStatus().isEmpty()) qw.eq("status", query.getStatus());
    qw.orderByAsc("create_time");
    Page<SmsChannel> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<SmsChannel> result = channelMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 启用渠道列表（模板下拉，对齐 channelEnabledList，仅 id/signature/code）
  public List<SmsChannel> channelEnabledList() {
    QueryWrapper<SmsChannel> qw = new QueryWrapper<>();
    qw.select("id", "signature", "code").eq("status", "0").orderByAsc("create_time");
    return channelMapper.selectList(qw);
  }

  // 渠道详情（对齐 findChannelById）
  public SmsChannel findChannelById(Integer id) {
    return channelMapper.selectById(id);
  }

  // ========== 模板 ==========

  // 新增模板（对齐 addTemplate，编码查重）
  public void addTemplate(SmsDto.ReqAddSmsTemplate dto) {
    SmsTemplate exist = templateMapper.selectOne(new QueryWrapper<SmsTemplate>().eq("code", dto.getCode()).last("LIMIT 1"));
    if (exist != null) throw new ApiException("模板编码已存在");
    SmsTemplate template = new SmsTemplate();
    template.setCode(dto.getCode());
    template.setName(dto.getName());
    template.setContent(dto.getContent());
    template.setApiTemplateId(dto.getApiTemplateId());
    template.setChannelId(dto.getChannelId());
    template.setStatus(dto.getStatus());
    template.setRemark(dto.getRemark());
    templateMapper.insert(template);
  }

  // 编辑模板（对齐 updateTemplate，存在性校验）
  public void updateTemplate(SmsDto.ReqUpdateSmsTemplate dto) {
    SmsTemplate exist = templateMapper.selectById(dto.getId());
    if (exist == null) throw new ApiException("模板不存在");
    SmsTemplate template = new SmsTemplate();
    template.setId(dto.getId());
    template.setCode(dto.getCode());
    template.setName(dto.getName());
    template.setContent(dto.getContent());
    template.setApiTemplateId(dto.getApiTemplateId());
    template.setChannelId(dto.getChannelId());
    template.setStatus(dto.getStatus());
    templateMapper.updateById(template);
  }

  // 删除模板（物理删，批量，对齐 deleteTemplate）
  public void deleteTemplate(List<Integer> idArr) {
    if (idArr == null || idArr.isEmpty()) return;
    templateMapper.delete(new QueryWrapper<SmsTemplate>().in("id", idArr));
  }

  // 分页查询模板（对齐 templateList，create_time 升序）
  public PageTable templateList(SmsDto.ReqSmsTemplateList query) {
    QueryWrapper<SmsTemplate> qw = new QueryWrapper<>();
    if (query.getCode() != null && !query.getCode().isEmpty()) qw.like("code", query.getCode());
    if (query.getStatus() != null && !query.getStatus().isEmpty()) qw.eq("status", query.getStatus());
    qw.orderByAsc("create_time");
    Page<SmsTemplate> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<SmsTemplate> result = templateMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 模板详情（对齐 findTemplateById）
  public SmsTemplate findTemplateById(Integer id) {
    return templateMapper.selectById(id);
  }

  // ========== 日志 ==========

  // 分页查询发送日志（对齐 logList，id 降序）
  public PageTable logList(SmsDto.ReqSmsLogList query) {
    QueryWrapper<SmsLog> qw = new QueryWrapper<>();
    if (query.getMobile() != null && !query.getMobile().isEmpty()) qw.like("mobile", query.getMobile());
    if (query.getSendStatus() != null && !query.getSendStatus().isEmpty()) qw.eq("send_status", query.getSendStatus());
    qw.orderByDesc("id");
    Page<SmsLog> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<SmsLog> result = smsLogMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // params Map → JSON 字符串（落日志用）
  private String writeJson(Map<String, Object> params) {
    try {
      return mapper.writeValueAsString(params);
    } catch (Exception e) {
      log.error("serialize sms params failed", e);
      return null;
    }
  }
}
