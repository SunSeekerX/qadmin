import { defineContract } from '@/lib/types'
import { unauthorized, validationError, bizError } from '@/lib/schemas'

// 登录/鉴权边界专项：畸形 token、错误凭据、协议异常
// 黑盒：不看实现，从外部打各种凭据变体
// 白盒：ReqLoginDto 只要求 @IsString() username/password，验证码 uuid/code @IsOptional()
export default defineContract({
  module: 'boundary.login',
  endpoints: [
    // ===== 错误凭据 =====
    {
      id: 'login_wrong_password',
      method: 'POST',
      path: '/login',
      description: '密码错误应业务失败',
      auth: 'none',
      expect: 'bizError',
      request: { body: { username: 'admin', password: 'wrong_password_123', code: '', uuid: '' } },
      response: { status: 200, schema: bizError() },
    },
    {
      id: 'login_nonexistent_user',
      method: 'POST',
      path: '/login',
      description: '不存在用户应业务失败',
      auth: 'none',
      expect: 'bizError',
      request: { body: { username: 'qa_nonexistent_user_xyz', password: 'Test123456', code: '', uuid: '' } },
      response: { status: 200, schema: bizError() },
    },
    {
      id: 'login_empty_username',
      method: 'POST',
      path: '/login',
      description: '空用户名应校验失败或业务失败',
      auth: 'none',
      expect: 'bizError',
      request: { body: { username: '', password: 'Test123456', code: '', uuid: '' } },
      response: { status: 200, schema: bizError() },
    },
    {
      id: 'login_empty_password',
      method: 'POST',
      path: '/login',
      description: '空密码应校验失败或业务失败',
      auth: 'none',
      expect: 'bizError',
      request: { body: { username: 'admin', password: '', code: '', uuid: '' } },
      response: { status: 200, schema: bizError() },
    },

    // ===== 畸形 token =====
    {
      id: 'getinfo_garbage_token',
      method: 'GET',
      path: '/getInfo',
      description: '垃圾 token 应鉴权失败',
      auth: 'admin',
      expect: 'unauthorized',
      request: { headers: { 'Authorization': 'Bearer garbage.not.a.jwt.token' } },
      response: { status: 200, schema: unauthorized() },
    },
    {
      id: 'getinfo_empty_bearer',
      method: 'GET',
      path: '/getInfo',
      description: '空 Bearer 值应鉴权失败',
      auth: 'admin',
      expect: 'unauthorized',
      request: { headers: { 'Authorization': 'Bearer ' } },
      response: { status: 200, schema: unauthorized() },
    },
    {
      id: 'getinfo_no_bearer_prefix',
      method: 'GET',
      path: '/getInfo',
      description: '无 Bearer 前缀的 token 应鉴权失败',
      auth: 'admin',
      expect: 'unauthorized',
      request: { headers: { 'Authorization': 'some-random-string' } },
      response: { status: 200, schema: unauthorized() },
    },

    // ===== 登录 body 类型混淆 =====
    {
      id: 'login_username_as_number',
      method: 'POST',
      path: '/login',
      description: '用户名传数字应校验失败',
      auth: 'none',
      expect: 'validation',
      request: { body: { username: 12345, password: 'Test123456', code: '', uuid: '' } },
      response: { status: 400, schema: validationError() },
    },
    {
      id: 'login_password_as_array',
      method: 'POST',
      path: '/login',
      description: '密码传数组应校验失败',
      auth: 'none',
      expect: 'validation',
      request: { body: { username: 'admin', password: ['a', 'b'], code: '', uuid: '' } },
      response: { status: 400, schema: validationError() },
    },
    {
      id: 'login_password_as_null',
      method: 'POST',
      path: '/login',
      description: '密码传 null 应校验失败',
      auth: 'none',
      expect: 'validation',
      request: { body: { username: 'admin', password: null, code: '', uuid: '' } },
      response: { status: 400, schema: validationError() },
    },
  ],
})
