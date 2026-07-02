package com.qadmin.modules.system.mail;

import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.util.List;
import java.util.Map;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.metadata.IPage;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.qadmin.common.ApiException;
import com.qadmin.common.PageTable;
import com.qadmin.modules.system.mail.dto.MailDto;
import com.qadmin.modules.system.mail.entity.MailAccount;
import com.qadmin.modules.system.mail.entity.MailLog;
import com.qadmin.modules.system.mail.entity.MailTemplate;
import com.qadmin.modules.system.mail.mapper.MailAccountMapper;
import com.qadmin.modules.system.mail.mapper.MailLogMapper;
import com.qadmin.modules.system.mail.mapper.MailTemplateMapper;
import org.springframework.stereotype.Service;

// 邮件领域服务（对齐 NestJS mail.service.ts）：账号/模板 CRUD + 按模板编码发送落日志
@Service
public class MailService {

  // 占位符正则 {param}（对齐 NestJS render 的 /\{(\w+)\}/g）
  private static final Pattern PLACEHOLDER = Pattern.compile("\\{(\\w+)\\}");

  private final MailAccountMapper accountMapper;
  private final MailTemplateMapper templateMapper;
  private final MailLogMapper mailLogMapper;

  public MailService(MailAccountMapper accountMapper, MailTemplateMapper templateMapper, MailLogMapper mailLogMapper) {
    this.accountMapper = accountMapper;
    this.templateMapper = templateMapper;
    this.mailLogMapper = mailLogMapper;
  }

  // 模板渲染：{param} 替换为 params 对应值，缺失保留原占位（对齐 NestJS render）
  private static String render(String content, Map<String, Object> params) {
    if (params == null || content == null) return content;
    Matcher m = PLACEHOLDER.matcher(content);
    StringBuilder sb = new StringBuilder();
    while (m.find()) {
      String key = m.group(1);
      Object val = params.get(key);
      String rep = val != null ? String.valueOf(val) : "{" + key + "}";
      m.appendReplacement(sb, Matcher.quoteReplacement(rep));
    }
    m.appendTail(sb);
    return sb.toString();
  }

  // 按模板编码发邮件，落发送日志，返回结果（对齐 NestJS send）
  public MailSendResult send(String to, String templateCode, Map<String, Object> params) {
    MailTemplate template = templateMapper.selectOne(
        new QueryWrapper<MailTemplate>().eq("code", templateCode).eq("status", "0"));
    if (template == null) throw new ApiException("邮件模板不存在或已停用");
    MailAccount account = accountMapper.selectOne(
        new QueryWrapper<MailAccount>().eq("id", template.getAccountId()).eq("status", "0"));
    if (account == null) throw new ApiException("邮箱账号不存在或已停用");
    String title = render(template.getTitle(), params);
    String content = render(template.getContent(), params);
    MailLog log = new MailLog();
    log.setAccountId(account.getId());
    log.setTemplateId(template.getId());
    log.setTemplateCode(templateCode);
    log.setToMail(to);
    log.setTitle(title);
    log.setContent(content);
    log.setCreateTime(LocalDateTime.now(ZoneOffset.UTC));
    MailSendResult result = MailSender.sendMail(account, to, title, content, template.getNickname());
    log.setSendStatus(result.isSuccess() ? "1" : "2");
    String err = result.getError() != null ? result.getError() : "";
    log.setErrorMsg(err.length() > 512 ? err.substring(0, 512) : err);
    mailLogMapper.insert(log);
    return result;
  }

  // ========== 账号 ==========

  // 新增账号（对齐 addAccount，时间由审计填充）
  public void addAccount(MailDto.ReqSaveMailAccount dto, String userName) {
    MailAccount account = new MailAccount();
    account.setName(dto.getName());
    account.setMail(dto.getMail());
    account.setUsername(dto.getUsername());
    account.setPassword(dto.getPassword());
    account.setHost(dto.getHost());
    account.setPort(dto.getPort());
    account.setSsl(dto.getSsl());
    account.setStatus(dto.getStatus());
    account.setRemark(dto.getRemark());
    account.setCreateBy(userName);
    account.setUpdateBy(userName);
    accountMapper.insert(account);
  }

  // 编辑账号（对齐 updateAccount，校验存在）
  public void updateAccount(MailDto.ReqSaveMailAccount dto, String userName) {
    MailAccount exist = accountMapper.selectById(dto.getId());
    if (exist == null) throw new ApiException("账号不存在");
    MailAccount account = new MailAccount();
    account.setId(dto.getId());
    account.setName(dto.getName());
    account.setMail(dto.getMail());
    account.setUsername(dto.getUsername());
    // 编辑时若回传掩码占位或空，保留原密码不覆盖（对齐 NestJS isMaskedOrEmpty）
    account.setPassword(com.qadmin.common.Sensitive.isMaskedOrEmpty(dto.getPassword()) ? exist.getPassword() : dto.getPassword());
    account.setHost(dto.getHost());
    account.setPort(dto.getPort());
    account.setSsl(dto.getSsl());
    account.setStatus(dto.getStatus());
    account.setUpdateBy(userName);
    account.setUpdateTime(LocalDateTime.now(ZoneOffset.UTC));
    accountMapper.updateById(account);
  }

  // 删除账号（物理删，批量，对齐 deleteAccount）
  public void deleteAccount(List<Integer> idArr) {
    if (idArr == null || idArr.isEmpty()) return;
    accountMapper.deleteByIds(idArr);
  }

  // 分页查询账号（对齐 accountList，createTime 升序）
  public PageTable accountList(MailDto.ReqMailAccountList query) {
    QueryWrapper<MailAccount> qw = new QueryWrapper<>();
    if (query.getMail() != null && !query.getMail().isEmpty()) qw.like("mail", query.getMail());
    if (query.getStatus() != null && !query.getStatus().isEmpty()) qw.eq("status", query.getStatus());
    qw.orderByAsc("create_time");
    Page<MailAccount> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<MailAccount> result = accountMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 启用账号列表（模板下拉，对齐 accountEnabledList，仅 id/name/mail）
  public List<MailAccount> accountEnabledList() {
    QueryWrapper<MailAccount> qw = new QueryWrapper<>();
    qw.select("id", "name", "mail").eq("status", "0").orderByAsc("create_time");
    return accountMapper.selectList(qw);
  }

  // 账号详情（对齐 findAccountById）
  public MailAccount findAccountById(Integer id) {
    return accountMapper.selectById(id);
  }

  // ========== 模板 ==========

  // 新增模板（对齐 addTemplate，校验编码唯一）
  public void addTemplate(MailDto.ReqSaveMailTemplate dto, String userName) {
    MailTemplate dup = templateMapper.selectOne(new QueryWrapper<MailTemplate>().eq("code", dto.getCode()));
    if (dup != null) throw new ApiException("模板编码已存在");
    MailTemplate template = new MailTemplate();
    template.setCode(dto.getCode());
    template.setName(dto.getName());
    template.setNickname(dto.getNickname());
    template.setTitle(dto.getTitle());
    template.setContent(dto.getContent());
    template.setAccountId(dto.getAccountId());
    template.setStatus(dto.getStatus());
    template.setRemark(dto.getRemark());
    template.setCreateBy(userName);
    template.setUpdateBy(userName);
    templateMapper.insert(template);
  }

  // 编辑模板（对齐 updateTemplate，校验存在）
  public void updateTemplate(MailDto.ReqSaveMailTemplate dto, String userName) {
    MailTemplate exist = templateMapper.selectById(dto.getId());
    if (exist == null) throw new ApiException("模板不存在");
    MailTemplate template = new MailTemplate();
    template.setId(dto.getId());
    template.setCode(dto.getCode());
    template.setName(dto.getName());
    template.setNickname(dto.getNickname());
    template.setTitle(dto.getTitle());
    template.setContent(dto.getContent());
    template.setAccountId(dto.getAccountId());
    template.setStatus(dto.getStatus());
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
  public PageTable templateList(MailDto.ReqMailTemplateList query) {
    QueryWrapper<MailTemplate> qw = new QueryWrapper<>();
    if (query.getCode() != null && !query.getCode().isEmpty()) qw.like("code", query.getCode());
    if (query.getStatus() != null && !query.getStatus().isEmpty()) qw.eq("status", query.getStatus());
    qw.orderByAsc("create_time");
    Page<MailTemplate> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<MailTemplate> result = templateMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 模板详情（对齐 findTemplateById）
  public MailTemplate findTemplateById(Integer id) {
    return templateMapper.selectById(id);
  }

  // ========== 日志 ==========

  // 分页查询发送日志（对齐 logList，id 降序）
  public PageTable logList(MailDto.ReqMailLogList query) {
    QueryWrapper<MailLog> qw = new QueryWrapper<>();
    if (query.getToMail() != null && !query.getToMail().isEmpty()) qw.like("to_mail", query.getToMail());
    if (query.getSendStatus() != null && !query.getSendStatus().isEmpty()) qw.eq("send_status", query.getSendStatus());
    qw.orderByDesc("id");
    Page<MailLog> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<MailLog> result = mailLogMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }
}
