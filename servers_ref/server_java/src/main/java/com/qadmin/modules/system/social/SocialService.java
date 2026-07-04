package com.qadmin.modules.system.social;

import java.net.URLEncoder;
import java.nio.charset.StandardCharsets;
import java.time.LocalDateTime;
import java.time.ZoneOffset;
import java.util.List;
import java.util.Map;

import com.baomidou.mybatisplus.core.conditions.query.QueryWrapper;
import com.baomidou.mybatisplus.core.metadata.IPage;
import com.baomidou.mybatisplus.extension.plugins.pagination.Page;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.qadmin.common.ApiException;
import com.qadmin.common.HttpClientUtil;
import com.qadmin.common.PageTable;
import com.qadmin.modules.system.social.dto.SocialDto;
import com.qadmin.modules.system.social.entity.SocialClient;
import com.qadmin.modules.system.social.entity.SocialUser;
import com.qadmin.modules.system.social.entity.SocialUserBind;
import com.qadmin.modules.system.social.mapper.SocialClientMapper;
import com.qadmin.modules.system.social.mapper.SocialUserBindMapper;
import com.qadmin.modules.system.social.mapper.SocialUserMapper;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.stereotype.Service;

// 社交登录领域服务（对齐 NestJS social.service.ts）。通用 OAuth2 流程：授权跳转 → 授权码换 token → 取用户信息 upsert 社交用户 → 解析绑定后台用户
// OAuth2 外呼统一走 HttpClientUtil（记录请求/响应日志，失败打完整堆栈）
@Service
public class SocialService {

  private static final Logger log = LoggerFactory.getLogger(SocialService.class);
  private final SocialClientMapper clientMapper;
  private final SocialUserMapper socialUserMapper;
  private final SocialUserBindMapper bindMapper;
  private final ObjectMapper mapper;

  public SocialService(SocialClientMapper clientMapper, SocialUserMapper socialUserMapper,
                       SocialUserBindMapper bindMapper, ObjectMapper mapper) {
    this.clientMapper = clientMapper;
    this.socialUserMapper = socialUserMapper;
    this.bindMapper = bindMapper;
    this.mapper = mapper;
  }

  // 取指定平台正常状态的客户端配置（对齐 getClient）
  private SocialClient getClient(String type) {
    QueryWrapper<SocialClient> qw = new QueryWrapper<>();
    qw.eq("type", type).eq("status", "0").last("LIMIT 1");
    SocialClient client = clientMapper.selectOne(qw);
    if (client == null) throw new ApiException("社交平台[" + type + "]未配置或已停用");
    return client;
  }

  // 构建授权跳转地址（对齐 buildAuthorizeUrl）
  public String buildAuthorizeUrl(String type, String redirectUri, String state) {
    SocialClient client = getClient(type);
    StringBuilder params = new StringBuilder();
    appendParam(params, "client_id", client.getClientId());
    appendParam(params, "redirect_uri", redirectUri);
    appendParam(params, "response_type", "code");
    appendParam(params, "scope", client.getScope() == null ? "" : client.getScope());
    appendParam(params, "state", state == null ? "" : state);
    return client.getAuthorizeUrl() + "?" + params;
  }

  // 授权码换 token 再取用户信息，upsert 社交用户（标准 OAuth2 流程，对齐 exchangeUser）
  public SocialUser exchangeUser(String type, String code, String redirectUri) {
    SocialClient client = getClient(type);

    // 授权码换 token（POST x-www-form-urlencoded）
    StringBuilder tokenBody = new StringBuilder();
    appendParam(tokenBody, "client_id", client.getClientId());
    appendParam(tokenBody, "client_secret", client.getClientSecret());
    appendParam(tokenBody, "code", code);
    appendParam(tokenBody, "grant_type", "authorization_code");
    appendParam(tokenBody, "redirect_uri", redirectUri);
    Map<String, Object> tokenJson = postForm(client.getTokenUrl(), tokenBody.toString());
    Object accessTokenObj = tokenJson.get("access_token");
    String accessToken = accessTokenObj == null ? null : String.valueOf(accessTokenObj);
    if (accessToken == null || accessToken.isEmpty()) throw new ApiException("获取访问令牌失败");

    // 带 Bearer token 取用户信息
    Map<String, Object> userInfo = getWithBearer(client.getUserInfoUrl(), accessToken);
    Object openidObj = userInfo.get(client.getOpenidField());
    String openid = openidObj == null ? "" : String.valueOf(openidObj);
    if (openid.isEmpty()) throw new ApiException("获取社交用户标识失败");
    Object nicknameObj = userInfo.get(client.getNicknameField());
    String nickname = nicknameObj == null ? "" : String.valueOf(nicknameObj);
    Object avatarObj = userInfo.get(client.getAvatarField());
    String avatar = avatarObj == null ? "" : String.valueOf(avatarObj);
    String rawInfo = writeJson(userInfo);

    // upsert：已存在则更新昵称/头像/原始信息，否则新增
    QueryWrapper<SocialUser> qw = new QueryWrapper<>();
    qw.eq("client_type", type).eq("openid", openid).last("LIMIT 1");
    SocialUser social = socialUserMapper.selectOne(qw);
    if (social != null) {
      SocialUser upd = new SocialUser();
      upd.setId(social.getId());
      upd.setNickname(nickname);
      upd.setAvatar(avatar);
      upd.setRawInfo(rawInfo);
      upd.setUpdateTime(LocalDateTime.now(ZoneOffset.UTC));
      socialUserMapper.updateById(upd);
      social.setNickname(nickname);
      social.setAvatar(avatar);
    } else {
      social = new SocialUser();
      social.setClientType(type);
      social.setOpenid(openid);
      social.setNickname(nickname);
      social.setAvatar(avatar);
      social.setRawInfo(rawInfo);
      socialUserMapper.insert(social);
    }
    return social;
  }

  // 社交登录：换取社交用户并解析其绑定的后台用户编号，未绑定返回 null（对齐 resolveLoginUser）
  public Integer resolveLoginUser(String type, String code, String redirectUri) {
    SocialUser social = exchangeUser(type, code, redirectUri);
    QueryWrapper<SocialUserBind> qw = new QueryWrapper<>();
    qw.eq("client_type", type).eq("social_user_id", social.getId()).last("LIMIT 1");
    SocialUserBind bind = bindMapper.selectOne(qw);
    return bind == null ? null : bind.getUserId();
  }

  // 绑定第三方账号到当前用户（对齐 bind）
  public void bind(Integer userId, String type, String code, String redirectUri) {
    SocialUser social = exchangeUser(type, code, redirectUri);
    QueryWrapper<SocialUserBind> qw = new QueryWrapper<>();
    qw.eq("client_type", type).eq("social_user_id", social.getId()).last("LIMIT 1");
    SocialUserBind exist = bindMapper.selectOne(qw);
    if (exist != null && !exist.getUserId().equals(userId)) throw new ApiException("该社交账号已绑定其他用户");
    if (exist != null) return;
    SocialUserBind bind = new SocialUserBind();
    bind.setUserId(userId);
    bind.setClientType(type);
    bind.setSocialUserId(social.getId());
    bindMapper.insert(bind);
  }

  // 解绑（对齐 unbind）
  public void unbind(Integer userId, String type) {
    QueryWrapper<SocialUserBind> qw = new QueryWrapper<>();
    qw.eq("user_id", userId).eq("client_type", type);
    bindMapper.delete(qw);
  }

  // 我的绑定列表（对齐 myBinds）
  public List<SocialUserBind> myBinds(Integer userId) {
    QueryWrapper<SocialUserBind> qw = new QueryWrapper<>();
    qw.eq("user_id", userId);
    return bindMapper.selectList(qw);
  }

  // ========== 客户端配置 ==========

  // 新增客户端（对齐 addClient）
  public void addClient(SocialDto.ReqSaveClient dto) {
    SocialClient client = toClient(dto);
    clientMapper.insert(client);
  }

  // 编辑客户端（对齐 updateClient，先校验存在）
  public void updateClient(SocialDto.ReqSaveClient dto) {
    SocialClient exist = clientMapper.selectById(dto.getId());
    if (exist == null) throw new ApiException("客户端配置不存在");
    SocialClient client = toClient(dto);
    client.setId(dto.getId());
    // 编辑时若回传掩码占位或空，保留原 clientSecret 不覆盖（出参 @JsonIgnore 隐藏，前端提交多为空，对齐 NestJS isMaskedOrEmpty）
    if (com.qadmin.common.Sensitive.isMaskedOrEmpty(dto.getClientSecret())) client.setClientSecret(exist.getClientSecret());
    client.setUpdateTime(LocalDateTime.now(ZoneOffset.UTC));
    clientMapper.updateById(client);
  }

  // 通过 id 数组删除（物理删，批量，对齐 deleteClient）
  public void deleteClient(List<Integer> idArr) {
    if (idArr == null || idArr.isEmpty()) return;
    clientMapper.deleteByIds(idArr);
  }

  // 客户端分页列表（对齐 clientList，name 模糊、status 精确，按 createTime 升序）
  public PageTable clientList(SocialDto.ReqClientList query) {
    QueryWrapper<SocialClient> qw = new QueryWrapper<>();
    if (query.getName() != null && !query.getName().isEmpty()) qw.like("name", query.getName());
    if (query.getStatus() != null && !query.getStatus().isEmpty()) qw.eq("status", query.getStatus());
    qw.orderByAsc("create_time");
    Page<SocialClient> page = new Page<>(query.getPageNum(), query.getPageSize());
    IPage<SocialClient> result = clientMapper.selectPage(page, qw);
    return new PageTable(result.getRecords(), result.getTotal());
  }

  // 通过 id 查客户端（编辑回显，对齐 findClientById）
  public SocialClient findClientById(Integer id) {
    return clientMapper.selectById(id);
  }

  // DTO → 实体（新增/编辑共用字段拷贝）
  private SocialClient toClient(SocialDto.ReqSaveClient dto) {
    SocialClient client = new SocialClient();
    client.setName(dto.getName());
    client.setType(dto.getType());
    client.setClientId(dto.getClientId());
    client.setClientSecret(dto.getClientSecret());
    client.setAuthorizeUrl(dto.getAuthorizeUrl());
    client.setTokenUrl(dto.getTokenUrl());
    client.setUserInfoUrl(dto.getUserInfoUrl());
    client.setScope(dto.getScope());
    client.setOpenidField(dto.getOpenidField());
    client.setNicknameField(dto.getNicknameField());
    client.setAvatarField(dto.getAvatarField());
    client.setStatus(dto.getStatus());
    client.setRemark(dto.getRemark());
    return client;
  }

  // ========== OAuth2 HTTP 外呼（统一走 HttpClientUtil） ==========

  // POST x-www-form-urlencoded，响应解析为 JSON Map（外呼失败由 HttpClientUtil 打完整堆栈后抛，这里转 ApiException）
  private Map<String, Object> postForm(String url, String body) {
    try {
      HttpClientUtil.HttpResult res = HttpClientUtil.post(url, HttpClientUtil.formHeaders(), body, "OAuth2-Token");
      return parseJson(res.getBody());
    } catch (Exception e) {
      throw new ApiException("OAuth2 令牌请求失败");
    }
  }

  // GET 带 Bearer token，响应解析为 JSON Map（外呼失败由 HttpClientUtil 打完整堆栈后抛，这里转 ApiException）
  private Map<String, Object> getWithBearer(String url, String accessToken) {
    try {
      Map<String, String> headers = new java.util.LinkedHashMap<>();
      headers.put("Authorization", "Bearer " + accessToken);
      headers.put("Accept", "application/json");
      HttpClientUtil.HttpResult res = HttpClientUtil.get(url, headers, "OAuth2-UserInfo");
      return parseJson(res.getBody());
    } catch (Exception e) {
      throw new ApiException("OAuth2 用户信息请求失败");
    }
  }

  // 响应体反序列化为 Map（容错：空/非 JSON 返回空 Map，对齐 NestJS .catch(()=>({})))
  @SuppressWarnings("unchecked")
  private Map<String, Object> parseJson(String body) {
    if (body == null || body.isEmpty()) return Map.of();
    try {
      return mapper.readValue(body, Map.class);
    } catch (Exception e) {
      log.error("parse OAuth2 response failed", e);
      return Map.of();
    }
  }

  // 对象序列化为 JSON 字符串（用于存 raw_info）
  private String writeJson(Object obj) {
    try {
      return mapper.writeValueAsString(obj);
    } catch (Exception e) {
      log.error("serialize social raw info failed", e);
      return "";
    }
  }

  // 拼接 URL query 参数（& 分隔，值做 URL 编码）
  private void appendParam(StringBuilder sb, String key, String value) {
    if (sb.length() > 0) sb.append("&");
    sb.append(key).append("=").append(URLEncoder.encode(value, StandardCharsets.UTF_8));
  }
}
