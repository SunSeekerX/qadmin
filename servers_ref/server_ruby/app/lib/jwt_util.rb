require 'jwt'

# JWT HS256，payload 逐字对齐 NestJS/PHP：{userId, pv, sid, tenantId, iat, exp}
# secret = Env.jwt_secret（dev 默认 qadmin-dev-shared-jwt-secret，与 NestJS 一致才能互验）
module JwtUtil
  module_function

  ALGO = 'HS256'.freeze

  # 签发：expiresIn = token_period 秒
  def generate(user_id:, pv:, sid:, tenant_id:)
    now = Time.now.to_i
    payload = {
      'userId' => user_id,
      'pv' => pv,
      'sid' => sid,
      'tenantId' => tenant_id,
      'iat' => now,
      'sat' => now,
      'idle' => Env.admin_session_idle_period,
      'exp' => now + Env.token_period,
    }
    JWT.encode(payload, Env.jwt_secret, ALGO)
  end

  # 正常解析（校验签名 + 过期），失败抛 JWT::DecodeError
  def parse(token)
    decoded, = JWT.decode(token, Env.jwt_secret, true, { algorithm: ALGO })
    decoded
  end

  # 容忍过期解析（仍校验签名），用于 logout 清服务端态；失败返回 nil
  def parse_ignore_expiry(token)
    decoded, = JWT.decode(token, Env.jwt_secret, true, { algorithm: ALGO, verify_expiration: false })
    decoded
  rescue JWT::DecodeError => e
    warn e.full_message
    nil
  end
end
