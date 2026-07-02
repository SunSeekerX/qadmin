package com.qadmin.modules.system.notify;

import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.conditions.update.UpdateWrapper;
import com.baomidou.mybatisplus.core.metadata.IPage;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.qadmin.common.ApiException;
import com.qadmin.common.PageTable;
import com.qadmin.modules.system.notify.dto.NotifyDto;
import com.qadmin.modules.system.notify.entity.NotifyMessage;
import com.qadmin.modules.system.notify.entity.NotifyTemplate;
import com.qadmin.modules.system.notify.mapper.NotifyMessageMapper;
import com.qadmin.modules.system.notify.mapper.NotifyTemplateMapper;
import org.springframework.stereotype.Service;

// 站内信领域服务（对齐 NestJS notify.service.ts）
// send/sendBatch 供其他业务模块调用（对齐 NestJS exports: NotifyService）
// 注：NestJS send 末尾 appEvents.emit('notify',...) 仅供可选 WebSocket 订阅，本端无 WS 层故省略
@Service
public class NotifyService {

  // 模板占位 {key}，对齐 NestJS render 正则 /\{(\w+)\}/g
  private static final Pattern PLACEHOLDER = Pattern.compile("\\{(\\w+)\\}");

  private final NotifyTemplateMapper templateMapper;
  private final NotifyMessageMapper messageMapper;

  public NotifyService(NotifyTemplateMapper templateMapper, NotifyMessageMapper messageMapper) {
    this.templateMapper = templateMapper;
    this.messageMapper = messageMapper;
  }

  // 纯函数：模板渲染，{key} 替换为 params[key]，缺失保留占位（对齐 NestJS render）
  private static String render(String content, Map<String, Object> params) {
    if (params == null || params.isEmpty()) return content;
    Matcher matcher = PLACEHOLDER.matcher(content);
    StringBuilder sb = new StringBuilder();
    while (matcher.find()) {
      String key = matcher.group(1);
      Object val = params.get(key);
      String replacement = val != null ? String.valueOf(val) : "{" + key + "}";
      matcher.appendReplacement(sb, Matcher.quoteReplacement(replacement));
    }
    matcher.appendTail(sb);
    return sb.toString();
  }

  // ========== 发送（供其他业务调用） ==========

  // 按模板编码向单个用户发站内信（对齐 send）
  public void send(String code, Integer userId, Map<String, Object> params) {
    NotifyTemplate template = findEnabledTemplate(code);
    NotifyMessage message = new NotifyMessage();
    message.setUserId(userId);
    message.setTemplateId(template.getId());
    message.setTemplateCode(code);
    message.setTemplateNickname(template.getNickname());
    message.setTemplateContent(render(template.getContent(), params));
    message.setTemplateType(template.getType());
    message.setReadStatus("0");
    messageMapper.insert(message);
  }

  // 批量向多个用户发同一模板（对齐 sendBatch，单条多值 INSERT 防逐条循环）
  public void sendBatch(String code, List<Integer> userIdArr, Map<String, Object> params) {
    if (userIdArr == null || userIdArr.isEmpty()) return;
    NotifyTemplate template = findEnabledTemplate(code);
    String content = render(template.getContent(), params);
    List<NotifyMessage> rows = new ArrayList<>();
    for (Integer userId : userIdArr) {
      NotifyMessage message = new NotifyMessage();
      message.setUserId(userId);
      message.setTemplateId(template.getId());
      message.setTemplateCode(code);
      message.setTemplateNickname(template.getNickname());
      message.setTemplateContent(content);
      message.setTemplateType(template.getType());
      message.setReadStatus("0");
      rows.add(message);
    }
    // 按 1000 分片防超 max_allowed_packet
    for (int i = 0; i < rows.size(); i += 1000) {
      messageMapper.insertBatch(rows.subList(i, Math.min(i + 1000, rows.size())), "system");
    }
  }

  // 取启用模板（不存在或停用抛错，对齐 NestJS findOneBy({code,status:'0'})）
  private NotifyTemplate findEnabledTemplate(String code) {
    QueryWrapper<NotifyTemplate> qw = new QueryWrapper<>();
    qw.eq("code", code).eq("status", "0").last("LIMIT 1");
    NotifyTemplate template = templateMapper.selectOne(qw);
    if (template == null) throw new ApiException("通知模板[" + code + "]不存在或已停用");
    return template;
  }

  // ========== 我的消息 ==========

  // 我的站内信分页（仅本人，对齐 myList，id DESC）
  public PageTable myList(Integer userId, NotifyDto.ReqMyMessageList query) {
    QueryWrapper<NotifyMessage> qw = new QueryWrapper<>();
    qw.eq("user_id", userId);
    if (query.getReadStatus() != null && !query.getReadStatus().isEmpty()) qw.eq("read_status", query.getReadStatus());
    qw.orderByDesc("id");
    Page<NotifyMessage> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<NotifyMessage> result = messageMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 未读数量（对齐 unreadCount）
  public long unreadCount(Integer userId) {
    QueryWrapper<NotifyMessage> qw = new QueryWrapper<>();
    qw.eq("user_id", userId).eq("read_status", "0");
    return messageMapper.selectCount(qw);
  }

  // 标记已读（仅本人未读消息，对齐 markRead）
  public void markRead(Integer userId, List<Integer> idArr) {
    if (idArr == null || idArr.isEmpty()) return;
    LocalDateTime now = LocalDateTime.now(ZoneOffset.UTC);
    UpdateWrapper<NotifyMessage> uw = new UpdateWrapper<>();
    uw.in("id", idArr).eq("user_id", userId).eq("read_status", "0")
        .set("read_status", "1").set("read_time", now).set("update_time", now);
    messageMapper.update(null, uw);
  }

  // 全部已读（仅本人未读消息，对齐 markAllRead）
  public void markAllRead(Integer userId) {
    LocalDateTime now = LocalDateTime.now(ZoneOffset.UTC);
    UpdateWrapper<NotifyMessage> uw = new UpdateWrapper<>();
    uw.eq("user_id", userId).eq("read_status", "0")
        .set("read_status", "1").set("read_time", now).set("update_time", now);
    messageMapper.update(null, uw);
  }

  // 删除本人消息（物理删，按 userId 归属，对齐 deleteMessage）
  public void deleteMessage(Integer userId, List<Integer> idArr) {
    if (idArr == null || idArr.isEmpty()) return;
    QueryWrapper<NotifyMessage> qw = new QueryWrapper<>();
    qw.in("id", idArr).eq("user_id", userId);
    messageMapper.delete(qw);
  }

  // ========== 模板管理 ==========

  // 新增模板（编码查重，对齐 addTemplate）
  public void addTemplate(NotifyDto.ReqSaveTemplate dto, String userName) {
    QueryWrapper<NotifyTemplate> qw = new QueryWrapper<>();
    qw.eq("code", dto.getCode());
    if (templateMapper.selectCount(qw) > 0) throw new ApiException("模板编码已存在");
    NotifyTemplate template = new NotifyTemplate();
    template.setName(dto.getName());
    template.setCode(dto.getCode());
    template.setNickname(dto.getNickname());
    template.setContent(dto.getContent());
    template.setType(dto.getType());
    template.setStatus(dto.getStatus());
    template.setRemark(dto.getRemark());
    template.setCreateBy(userName);
    template.setUpdateBy(userName);
    templateMapper.insert(template);
  }

  // 编辑模板（校验存在，对齐 updateTemplate）
  public void updateTemplate(NotifyDto.ReqSaveTemplate dto, String userName) {
    NotifyTemplate exist = templateMapper.selectById(dto.getId());
    if (exist == null) throw new ApiException("模板不存在");
    NotifyTemplate template = new NotifyTemplate();
    template.setId(dto.getId());
    template.setName(dto.getName());
    template.setCode(dto.getCode());
    template.setNickname(dto.getNickname());
    template.setContent(dto.getContent());
    template.setType(dto.getType());
    template.setStatus(dto.getStatus());
    template.setRemark(dto.getRemark());
    template.setUpdateBy(userName);
    template.setUpdateTime(LocalDateTime.now(ZoneOffset.UTC));
    templateMapper.updateById(template);
  }

  // 删除模板（物理删，批量，对齐 deleteTemplate）
  public void deleteTemplate(List<Integer> idArr) {
    if (idArr == null || idArr.isEmpty()) return;
    templateMapper.deleteByIds(idArr);
  }

  // 分页查询模板（对齐 templateList，createTime 升序）
  public PageTable templateList(NotifyDto.ReqTemplateList query) {
    QueryWrapper<NotifyTemplate> qw = new QueryWrapper<>();
    if (query.getName() != null && !query.getName().isEmpty()) qw.like("name", query.getName());
    if (query.getCode() != null && !query.getCode().isEmpty()) qw.like("code", query.getCode());
    if (query.getStatus() != null && !query.getStatus().isEmpty()) qw.eq("status", query.getStatus());
    qw.orderByAsc("create_time");
    Page<NotifyTemplate> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<NotifyTemplate> result = templateMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 模板详情（对齐 findTemplateById）
  public NotifyTemplate findTemplateById(Integer id) {
    return templateMapper.selectById(id);
  }
}
