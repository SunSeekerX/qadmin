require 'openssl'
require 'securerandom'
require 'json'
require 'cgi'

# 短信发送器，逐字对齐 NestJS sys_sms_sender.ts
# 内置渠道：debug（仅打印）/ http（通用网关）/ aliyun（ACS3-HMAC-SHA256）/ tencent（TC3-HMAC-SHA256）
# 返回 {success:, error?:}；外部请求经 HttpClient 统一记录
module SmsSender
  module_function

  # 工厂：按渠道 code 分发，未实现渠道返回提示错误（不抛）
  def send(channel, mobile, content, api_template_id, params)
    case channel.code
    when 'http'    then send_http(channel, mobile, content, api_template_id, params)
    when 'debug'   then send_debug(mobile, content)
    when 'aliyun'  then send_aliyun(channel, mobile, api_template_id, params)
    when 'tencent' then send_tencent(channel, mobile, api_template_id, params)
    else
      { success: false, error: "短信渠道[#{channel.code}]暂未实现，请使用 debug/http/aliyun/tencent 或扩展 sms_sender" }
    end
  end

  def send_debug(mobile, content)
    warn "[SMS-DEBUG] -> #{mobile}: #{content}"
    { success: true }
  end

  def send_http(channel, mobile, content, api_template_id, params)
    return { success: false, error: 'http 渠道未配置网关地址' } if channel.api_url.to_s.empty?

    body = JSON.generate(
      mobile: mobile, content: content, signature: channel.signature,
      apiKey: channel.api_key, apiTemplateId: api_template_id, params: params
    )
    res = HttpClient.request(channel.api_url, method: :post,
                                              headers: { 'Content-Type' => 'application/json' }, body: body, label: 'SMS')
    return { success: false, error: "网关返回 #{res.code}" } unless res.code.to_i.between?(200, 299)

    { success: true }
  end

  # 阿里云短信（Dysmsapi V3，ACS3-HMAC-SHA256）
  # 渠道字段：api_key=AccessKeyId，api_secret=AccessKeySecret，signature=短信签名；模板 api_template_id=TemplateCode
  ALIYUN_HOST = 'dysmsapi.aliyuncs.com'.freeze
  ALIYUN_VERSION = '2017-05-25'.freeze

  def send_aliyun(channel, mobile, api_template_id, params)
    return { success: false, error: 'aliyun 渠道未配置 apiKey/apiSecret' } if channel.api_key.to_s.empty? || channel.api_secret.to_s.empty?
    return { success: false, error: 'aliyun 渠道未配置短信签名' } if channel.signature.to_s.empty?

    query = {
      'PhoneNumbers' => mobile, 'SignName' => channel.signature,
      'TemplateCode' => api_template_id, 'TemplateParam' => JSON.generate(params || {})
    }
    canonical_query = query.keys.sort.map { |k| "#{percent_code(k)}=#{percent_code(query[k])}" }.join('&')
    hashed_payload = sha256_hex('')
    date = Time.now.utc.strftime('%Y-%m-%dT%H:%M:%SZ')
    headers = {
      'host' => ALIYUN_HOST, 'x-acs-version' => ALIYUN_VERSION, 'x-acs-action' => 'SendSms',
      'x-acs-date' => date, 'x-acs-signature-nonce' => SecureRandom.uuid, 'x-acs-content-sha256' => hashed_payload
    }
    sign_keys = headers.keys.sort
    canonical_headers = sign_keys.map { |k| "#{k}:#{headers[k].strip}\n" }.join
    signed_headers = sign_keys.join(';')
    canonical_request = ['POST', '/', canonical_query, canonical_headers, signed_headers, hashed_payload].join("\n")
    string_to_sign = "ACS3-HMAC-SHA256\n" + sha256_hex(canonical_request)
    signature = hmac256(channel.api_secret, string_to_sign).unpack1('H*')
    headers['Authorization'] = "ACS3-HMAC-SHA256 Credential=#{channel.api_key}, SignedHeaders=#{signed_headers}, Signature=#{signature}"

    res = HttpClient.request("https://#{ALIYUN_HOST}/?#{canonical_query}", method: :post, headers: headers, body: '', label: 'SMS-ALIYUN')
    data = parse_json(res.body)
    return { success: true } if data['Code'] == 'OK'

    { success: false, error: "#{data['Code'] || res.code}: #{data['Message'] || '阿里云短信发送失败'}" }
  end

  # 腾讯云短信（v3，TC3-HMAC-SHA256）
  # 渠道字段：api_key="secretId sdkAppId"，api_secret=SecretKey，signature=SignName；模板 api_template_id=TemplateId
  TENCENT_HOST = 'sms.tencentcloudapi.com'.freeze
  TENCENT_VERSION = '2021-01-11'.freeze
  TENCENT_REGION = 'ap-guangzhou'.freeze

  def send_tencent(channel, mobile, api_template_id, params)
    secret_id, sdk_app_id = channel.api_key.to_s.strip.split(/\s+/)
    return { success: false, error: 'tencent 渠道 apiKey 需配置为 "secretId sdkAppId"' } if secret_id.nil? || sdk_app_id.nil?
    return { success: false, error: 'tencent 渠道未配置 apiSecret' } if channel.api_secret.to_s.empty?

    action = 'SendSms'
    body = {
      'PhoneNumberSet' => [mobile], 'SmsSdkAppId' => sdk_app_id, 'SignName' => channel.signature,
      'TemplateId' => api_template_id, 'TemplateParamSet' => (params || {}).values.map(&:to_s)
    }
    body_json = JSON.generate(body)
    timestamp = Time.now.utc.to_i
    date = Time.at(timestamp).utc.strftime('%Y-%m-%d')
    canonical_headers = "content-type:application/json; charset=utf-8\nhost:#{TENCENT_HOST}\nx-tc-action:#{action.downcase}\n"
    signed_headers = 'content-type;host;x-tc-action'
    canonical_request = ['POST', '/', '', canonical_headers, signed_headers, sha256_hex(body_json)].join("\n")
    credential_scope = "#{date}/sms/tc3_request"
    string_to_sign = "TC3-HMAC-SHA256\n#{timestamp}\n#{credential_scope}\n#{sha256_hex(canonical_request)}"

    secret_date = hmac256("TC3#{channel.api_secret}", date)
    secret_service = hmac256(secret_date, 'sms')
    secret_signing = hmac256(secret_service, 'tc3_request')
    signature = hmac256(secret_signing, string_to_sign).unpack1('H*')

    headers = {
      'Content-Type' => 'application/json; charset=utf-8', 'Host' => TENCENT_HOST, 'X-TC-Action' => action,
      'X-TC-Timestamp' => timestamp.to_s, 'X-TC-Version' => TENCENT_VERSION, 'X-TC-Region' => TENCENT_REGION,
      'Authorization' => "TC3-HMAC-SHA256 Credential=#{secret_id}/#{credential_scope}, SignedHeaders=#{signed_headers}, Signature=#{signature}"
    }
    res = HttpClient.request("https://#{TENCENT_HOST}", method: :post, headers: headers, body: body_json, label: 'SMS-TENCENT')
    response = parse_json(res.body)['Response'] || {}
    return { success: false, error: "#{response['Error']['Code']}: #{response['Error']['Message']}" } if response['Error']

    send_status = response['SendStatusSet'] && response['SendStatusSet'][0]
    return { success: true } if send_status && send_status['Code'] == 'Ok'

    { success: false, error: send_status ? "#{send_status['Code']}: #{send_status['Message']}" : '腾讯云短信发送失败' }
  end

  # ========== 签名工具 ==========

  def sha256_hex(data) = OpenSSL::Digest::SHA256.hexdigest(data)
  def hmac256(key, data) = OpenSSL::HMAC.digest('SHA256', key, data)

  # 阿里云 RPC percent 编码（空格->%20，*->%2A，~ 保留）
  def percent_code(str)
    CGI.escape(str.to_s).gsub('+', '%20').gsub('%7E', '~').gsub('*', '%2A')
  end

  def parse_json(body)
    JSON.parse(body.to_s)
  rescue StandardError
    {}
  end
end
