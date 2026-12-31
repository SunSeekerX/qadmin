require 'json'
require 'uri'

# 社交登录服务：OAuth2 客户端配置 CRUD + 授权/换token/绑定/解绑。逐行对齐 NestJS SocialService / PHP SocialService
# 表名无前缀：social_client / social_user / social_user_bind（无 tenant_id）
# client_secret 明文落库（三套后端共库读写，加密会让别端把密文当 secret 发给 OAuth 平台），出参打码 ******
class SocialService
  class << self
    # 取启用客户端配置，缺失/停用抛错
    def get_client(type)
      client = SocialClient.where(type: type, status: '0').first
      raise ApiException.new("社交平台[#{type}]未配置或已停用") if client.nil?

      client
    end

    # 构建授权跳转地址
    def build_authorize_url(type, redirect_uri, state)
      client = get_client(type)
      query = URI.encode_www_form(
        client_id: client.client_id, redirect_uri: redirect_uri,
        response_type: 'code', scope: client.scope.to_s, state: state.to_s
      )
      "#{client.authorize_url}?#{query}"
    end

    # 授权码换 token 再取用户信息，upsert 社交用户（标准 OAuth2，走统一 HTTP 封装）
    def exchange_user(type, code, redirect_uri)
      client = get_client(type)
      token_body = URI.encode_www_form(
        client_id: client.client_id, client_secret: client.client_secret,
        code: code, grant_type: 'authorization_code', redirect_uri: redirect_uri
      )
      token_res = HttpClient.request(client.token_url, method: :post,
                                                       headers: { 'Content-Type' => 'application/x-www-form-urlencoded', 'Accept' => 'application/json' },
                                                       body: token_body, label: 'OAuth2')
      token_json = parse_json(token_res.body)
      access_token = token_json['access_token']
      raise ApiException.new('获取访问令牌失败') if access_token.nil? || access_token == ''

      user_res = HttpClient.request(client.user_info_url, method: :get,
                                                          headers: { 'Authorization' => "Bearer #{access_token}", 'Accept' => 'application/json' }, label: 'OAuth2')
      user_info = parse_json(user_res.body)
      openid = coerce_string(user_info[client.openid_field])
      raise ApiException.new('获取社交用户标识失败') if openid == ''

      nickname = coerce_string(user_info[client.nickname_field])
      avatar = coerce_string(user_info[client.avatar_field])
      raw_info = JSON.generate(user_info)

      now = Time.now.utc
      social = SocialUser.where(client_type: type, openid: openid).first
      if social
        SocialUser.where(id: social.id).update_all(nickname: nickname, avatar: avatar, raw_info: raw_info, update_time: now)
        social.nickname = nickname
        social.avatar = avatar
        social
      else
        SocialUser.create!(
          client_type: type, openid: openid, nickname: nickname, avatar: avatar, raw_info: raw_info,
          create_time: now, update_time: now
        )
      end
    end

    # 社交登录：换社交用户并解析其绑定的后台用户编号，未绑定返回 nil
    def resolve_login_user(type, code, redirect_uri)
      social = exchange_user(type, code, redirect_uri)
      bind = SocialUserBind.where(client_type: type, social_user_id: social.id).first
      bind ? bind.user_id.to_i : nil
    end

    # 社交登录发放令牌：对齐 NestJS issueTokenForSocial——忽略租户全局查 user → 复核 del/status → validTenant → 按真实租户签发
    def issue_token_for_social(user_id, ip:, lang: I18nCatalog::DEFAULT_LANG)
      user = TenantContext.run_ignore { UserService.find_by_id(user_id) }
      raise BizError.call('USER_NOT_EXIST', lang: lang) if user.nil? || user['del_flag'] != '0'
      raise BizError.call('USER_DISABLED', lang: lang) if user['status'] != '0'

      tenant_id = user['tenant_id'].to_i
      TenantService.valid_tenant(tenant_id, lang: lang) if TenantContext.enabled?
      TenantContext.run(tenant_id) { LoginService.issue_token(user, tenant_id, ip: ip, lang: lang) }
    end

    # 绑定第三方账号到当前用户：已绑他人抛错；已绑自己幂等返回；否则插入
    def bind(user_id, type, code, redirect_uri)
      social = exchange_user(type, code, redirect_uri)
      exist = SocialUserBind.where(client_type: type, social_user_id: social.id).first
      raise ApiException.new('该社交账号已绑定其他用户') if exist && exist.user_id.to_i != user_id
      return if exist

      now = Time.now.utc
      SocialUserBind.new(user_id: user_id, client_type: type, social_user_id: social.id,
                         create_time: now, update_time: now).save!
    end

    # 解绑：删除当前用户该平台绑定，0 行不报错
    def unbind(user_id, type)
      SocialUserBind.where(user_id: user_id, client_type: type).delete_all
    end

    # 我的绑定列表：当前用户全部绑定，无排序
    def my_binds(user_id)
      SocialUserBind.where(user_id: user_id).map { |r| bind_row(r) }
    end

    # ========== 客户端配置 ==========

    def add_client(dto)
      now = Time.now.utc
      SocialClient.new(client_attrs(dto).merge(create_time: now, update_time: now)).save!
    end

    # 编辑：先校验存在性，client_secret 打码值保持原值
    def update_client(dto)
      exist = SocialClient.where(id: dto['id']).first
      raise ApiException.new('客户端配置不存在') if exist.nil?

      attrs = client_attrs(dto)
      attrs[:client_secret] = exist.client_secret if Sensitive.masked_or_empty?(dto['clientSecret'])
      SocialClient.where(id: dto['id']).update_all(attrs.merge(update_time: Time.now.utc))
    end

    def delete_client(id_arr)
      ids = id_arr.map(&:to_i).select(&:positive?)
      SocialClient.where(id: ids).delete_all unless ids.empty?
    end

    def client_list(name: nil, status: nil, offset: 0, limit: 0)
      q = SocialClient.all
      q = q.where('name LIKE ?', "%#{name}%") if name && !name.empty?
      q = q.where(status: status) if status && !status.empty?
      total = q.count
      q = q.order(create_time: :asc)
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| client_row(r) }, total]
    end

    def find_client_by_id(id)
      row = SocialClient.where(id: id).first
      row ? client_row(row) : nil
    end

    private

    # camelCase dto -> DB 列（写入用），全列覆盖（对齐 Object.assign(new SysSocialClient(), dto)）
    def client_attrs(dto)
      {
        name: dto['name'], type: dto['type'], client_id: dto['clientId'], client_secret: dto['clientSecret'],
        authorize_url: dto['authorizeUrl'], token_url: dto['tokenUrl'], user_info_url: dto['userInfoUrl'],
        scope: dto['scope'], openid_field: dto['openidField'], nickname_field: dto['nicknameField'],
        avatar_field: dto['avatarField'], status: dto['status'], remark: dto['remark']
      }.reject { |_, v| v.nil? }
    end

    # 客户端行：全列 camelCase；clientSecret 出参打码 ******
    def client_row(r)
      {
        'id' => r.id, 'name' => r.name, 'type' => r.type, 'clientId' => r.client_id,
        'clientSecret' => Sensitive.mask_password(r.client_secret),
        'authorizeUrl' => r.authorize_url, 'tokenUrl' => r.token_url, 'userInfoUrl' => r.user_info_url,
        'scope' => r.scope, 'openidField' => r.openid_field, 'nicknameField' => r.nickname_field,
        'avatarField' => r.avatar_field, 'status' => r.status,
        'createTime' => r.create_time, 'updateTime' => r.update_time,
        'createBy' => r.create_by, 'updateBy' => r.update_by, 'remark' => r.remark
      }
    end

    def bind_row(r)
      {
        'id' => r.id, 'userId' => r.user_id, 'clientType' => r.client_type, 'socialUserId' => r.social_user_id,
        'createTime' => r.create_time, 'updateTime' => r.update_time,
        'createBy' => r.create_by, 'updateBy' => r.update_by, 'remark' => r.remark
      }
    end

    # 对齐 NestJS String(x ?? '')：数字/布尔强转字符串（GitHub 数字 id -> "12345"），nil -> ''
    def coerce_string(value)
      value.nil? ? '' : value.to_s
    end

    def parse_json(body)
      JSON.parse(body.to_s)
    rescue StandardError
      {}
    end
  end
end
