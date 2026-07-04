import { Logger } from '@nestjs/common'
import { createHash, createHmac, randomUUID } from 'crypto'

import { loggedFetch } from 'src/common/http_logger'
import { SysSmsChannel } from './system.entities'

// 短信发送器，等价芋道 SmsClient
// 内置渠道：debug（仅打印，开发用）/ http（通用 HTTP 网关）/ aliyun / tencent
// 扩展新渠道：实现 SmsSender 并在 createSmsSender 注册即可

export interface SmsSendResult {
  success: boolean
  error?: string
}

export interface SmsSender {
  send(channel: SysSmsChannel, mobile: string, content: string, apiTemplateId: string, params: Record<string, any>): Promise<SmsSendResult>
}

// ========== 签名工具 ==========

const sha256Hex = (data: string): string => createHash('sha256').update(data, 'utf8').digest('hex')
const hmac256 = (key: string | Buffer, data: string): Buffer => createHmac('sha256', key).update(data, 'utf8').digest()

// 阿里云 RPC 风格 percent 编码（空格→%20，*→%2A，~ 保留）
const percentCode = (str: string): string =>
  encodeURIComponent(str)
    .replace(/!/g, '%21')
    .replace(/'/g, '%27')
    .replace(/\(/g, '%28')
    .replace(/\)/g, '%29')
    .replace(/\*/g, '%2A')

// ========== 内置渠道 ==========

const smsLogger = new Logger('SmsSender')

class DebugSender implements SmsSender {
  async send(_channel: SysSmsChannel, mobile: string, content: string): Promise<SmsSendResult> {
    smsLogger.debug(`[SMS-DEBUG] -> ${mobile}: ${content}`)
    return { success: true }
  }
}

class HttpSender implements SmsSender {
  async send(channel: SysSmsChannel, mobile: string, content: string, apiTemplateId: string, params: Record<string, any>): Promise<SmsSendResult> {
    if (!channel.apiUrl) return { success: false, error: 'http 渠道未配置网关地址' }
    const res = await loggedFetch(
      channel.apiUrl,
      {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ mobile, content, signature: channel.signature, apiKey: channel.apiKey, apiTemplateId, params }),
      },
      { label: 'SMS' },
    )
    if (!res.ok) return { success: false, error: `网关返回 ${res.status}` }
    return { success: true }
  }
}

// 阿里云短信（Dysmsapi V3，签名算法 ACS3-HMAC-SHA256）
// 渠道字段：apiKey=AccessKeyId，apiSecret=AccessKeySecret，signature=短信签名；模板 apiTemplateId=TemplateCode
// 参考 https://help.aliyun.com/zh/sdk/product-overview/v3-request-structure-and-signature
class AliyunSender implements SmsSender {
  private static readonly HOST = 'dysmsapi.aliyuncs.com'
  private static readonly VERSION = '2017-05-25'

  async send(channel: SysSmsChannel, mobile: string, _content: string, apiTemplateId: string, params: Record<string, any>): Promise<SmsSendResult> {
    if (!channel.apiKey || !channel.apiSecret) return { success: false, error: 'aliyun 渠道未配置 apiKey/apiSecret' }
    if (!channel.signature) return { success: false, error: 'aliyun 渠道未配置短信签名' }

    // 1. 业务参数（key 升序），RPC 接口 query 拼在 URL 上、body 为空
    const query: Record<string, string> = {
      PhoneNumbers: mobile,
      SignName: channel.signature,
      TemplateCode: apiTemplateId,
      TemplateParam: JSON.stringify(params || {}),
    }
    const canonicalQuery = Object.keys(query)
      .sort()
      .map((key) => `${percentCode(key)}=${percentCode(query[key])}`)
      .join('&')

    // 2. 空请求体的哈希
    const hashedPayload = sha256Hex('')

    // 3. 规范化请求头（host + x-acs-*）
    const date = new Date().toISOString().replace(/\.\d{3}Z$/, 'Z')
    const headers: Record<string, string> = {
      host: AliyunSender.HOST,
      'x-acs-version': AliyunSender.VERSION,
      'x-acs-action': 'SendSms',
      'x-acs-date': date,
      'x-acs-signature-nonce': randomUUID(),
      'x-acs-content-sha256': hashedPayload,
    }
    const signKeys = Object.keys(headers).sort()
    const canonicalHeaders = signKeys.map((key) => `${key}:${headers[key].trim()}\n`).join('')
    const signedHeaders = signKeys.join(';')

    // 4. 计算 Authorization 签名
    const canonicalRequest = ['POST', '/', canonicalQuery, canonicalHeaders, signedHeaders, hashedPayload].join('\n')
    const stringToSign = 'ACS3-HMAC-SHA256\n' + sha256Hex(canonicalRequest)
    const signature = hmac256(channel.apiSecret, stringToSign).toString('hex')
    headers['Authorization'] = `ACS3-HMAC-SHA256 Credential=${channel.apiKey}, SignedHeaders=${signedHeaders}, Signature=${signature}`

    // 5. 发起请求
    const res = await loggedFetch(
      `https://${AliyunSender.HOST}/?${canonicalQuery}`,
      { method: 'POST', headers, body: '' },
      { label: 'SMS-ALIYUN' },
    )
    const data: any = await res.json().catch(() => ({}))
    if (data.Code === 'OK') return { success: true }
    return { success: false, error: `${data.Code || res.status}: ${data.Message || '阿里云短信发送失败'}` }
  }
}

// 腾讯云短信（签名方法 v3，TC3-HMAC-SHA256）
// 渠道字段：apiKey="secretId sdkAppId"（沿用芋道约定，避免改表结构），apiSecret=SecretKey，signature=SignName；模板 apiTemplateId=TemplateId
// 参考 https://cloud.tencent.com/document/product/382/52072
class TencentSender implements SmsSender {
  private static readonly HOST = 'sms.tencentcloudapi.com'
  private static readonly VERSION = '2021-01-11'
  private static readonly REGION = 'ap-guangzhou'

  async send(channel: SysSmsChannel, mobile: string, _content: string, apiTemplateId: string, params: Record<string, any>): Promise<SmsSendResult> {
    const [secretId, sdkAppId] = (channel.apiKey || '').trim().split(/\s+/)
    if (!secretId || !sdkAppId) return { success: false, error: 'tencent 渠道 apiKey 需配置为 "secretId sdkAppId"' }
    if (!channel.apiSecret) return { success: false, error: 'tencent 渠道未配置 apiSecret' }

    // 1. 请求体（TemplateParamSet 按顺序取参数值）
    const action = 'SendSms'
    const body = {
      PhoneNumberSet: [mobile],
      SmsSdkAppId: sdkAppId,
      SignName: channel.signature,
      TemplateId: apiTemplateId,
      TemplateParamSet: Object.values(params || {}).map((value) => String(value)),
    }
    const bodyJson = JSON.stringify(body)

    // 2. 规范化请求与签名
    const timestamp = Math.floor(Date.now() / 1000)
    const date = new Date(timestamp * 1000).toISOString().slice(0, 10)
    const canonicalHeaders = `content-type:application/json; charset=utf-8\nhost:${TencentSender.HOST}\nx-tc-action:${action.toLowerCase()}\n`
    const signedHeaders = 'content-type;host;x-tc-action'
    const canonicalRequest = ['POST', '/', '', canonicalHeaders, signedHeaders, sha256Hex(bodyJson)].join('\n')
    const credentialScope = `${date}/sms/tc3_request`
    const stringToSign = `TC3-HMAC-SHA256\n${timestamp}\n${credentialScope}\n${sha256Hex(canonicalRequest)}`

    const secretDate = hmac256('TC3' + channel.apiSecret, date)
    const secretService = hmac256(secretDate, 'sms')
    const secretSigning = hmac256(secretService, 'tc3_request')
    const signature = hmac256(secretSigning, stringToSign).toString('hex')

    // 3. 发起请求
    const headers: Record<string, string> = {
      'Content-Type': 'application/json; charset=utf-8',
      Host: TencentSender.HOST,
      'X-TC-Action': action,
      'X-TC-Timestamp': String(timestamp),
      'X-TC-Version': TencentSender.VERSION,
      'X-TC-Region': TencentSender.REGION,
      Authorization: `TC3-HMAC-SHA256 Credential=${secretId}/${credentialScope}, SignedHeaders=${signedHeaders}, Signature=${signature}`,
    }
    const res = await loggedFetch(`https://${TencentSender.HOST}`, { method: 'POST', headers, body: bodyJson }, { label: 'SMS-TENCENT' })
    const data: any = await res.json().catch(() => ({}))
    const response = data.Response || {}
    if (response.Error) return { success: false, error: `${response.Error.Code}: ${response.Error.Message}` }
    const sendStatus = response.SendStatusSet && response.SendStatusSet[0]
    if (sendStatus && sendStatus.Code === 'Ok') return { success: true }
    return { success: false, error: sendStatus ? `${sendStatus.Code}: ${sendStatus.Message}` : '腾讯云短信发送失败' }
  }
}

class UnsupportedSender implements SmsSender {
  constructor(private readonly code: string) {}
  async send(): Promise<SmsSendResult> {
    return { success: false, error: `短信渠道[${this.code}]暂未实现，请使用 debug/http/aliyun/tencent 或扩展 sms_sender` }
  }
}

export const createSmsSender = (code: string): SmsSender => {
  if (code === 'http') return new HttpSender()
  if (code === 'debug') return new DebugSender()
  if (code === 'aliyun') return new AliyunSender()
  if (code === 'tencent') return new TencentSender()
  return new UnsupportedSender(code)
}
