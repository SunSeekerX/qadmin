# 短信发送器，对齐 NestJS sms_sender.ts（等价芋道 SmsClient）
# 内置渠道：debug（仅打印，开发用）/ http（通用 HTTP 网关）/ aliyun / tencent
# 扩展新渠道：实现 _Sender.send 并在 create_sms_sender 注册即可
# 对外 HTTP 用 httpx.AsyncClient（新增依赖，见 RESULT notes）
import hashlib
import hmac
import json
import uuid
from datetime import datetime, timezone
from urllib.parse import quote

import httpx

from app.log import get_logger
from app.modules.system.sms_entities import SmsChannel


# 发送结果（对齐 SmsSendResult）
class SmsSendResult:
    def __init__(self, success: bool, error: str = ""):
        self.success = success
        self.error = error


# ========== 签名工具 ==========


def _sha256_hex(data: str) -> str:
    return hashlib.sha256(data.encode("utf-8")).hexdigest()


def _hmac256(key: bytes, data: str) -> bytes:
    return hmac.new(key, data.encode("utf-8"), hashlib.sha256).digest()


# 阿里云 RPC 风格 percent 编码（空格->%20，*->%2A，~ 保留）
def _percent_code(value: str) -> str:
    encoded = quote(value, safe="")
    return encoded.replace("+", "%20").replace("*", "%2A").replace("%7E", "~")


# ========== 内置渠道 ==========


# debug 渠道：仅打印，开发用
class _DebugSender:
    async def send(self, channel: SmsChannel, mobile: str, content: str, api_template_id: str, params: dict) -> SmsSendResult:
        get_logger("SMS-DEBUG").debug(f"-> {mobile}: {content}")
        return SmsSendResult(True)


# http 渠道：通用 HTTP 网关
class _HttpSender:
    async def send(self, channel: SmsChannel, mobile: str, content: str, api_template_id: str, params: dict) -> SmsSendResult:
        if not channel.api_url:
            return SmsSendResult(False, "http 渠道未配置网关地址")
        payload = {
            "mobile": mobile,
            "content": content,
            "signature": channel.signature,
            "apiKey": channel.api_key,
            "apiTemplateId": api_template_id,
            "params": params,
        }
        async with httpx.AsyncClient(timeout=15) as client:
            res = await client.post(channel.api_url, json=payload)
        if res.status_code >= 400:
            return SmsSendResult(False, f"网关返回 {res.status_code}")
        return SmsSendResult(True)


# 阿里云短信（Dysmsapi V3，签名算法 ACS3-HMAC-SHA256）
# 渠道字段：apiKey=AccessKeyId，apiSecret=AccessKeySecret，signature=短信签名；模板 apiTemplateId=TemplateCode
class _AliyunSender:
    HOST = "dysmsapi.aliyuncs.com"
    VERSION = "2017-05-25"

    async def send(self, channel: SmsChannel, mobile: str, content: str, api_template_id: str, params: dict) -> SmsSendResult:
        if not channel.api_key or not channel.api_secret:
            return SmsSendResult(False, "aliyun 渠道未配置 apiKey/apiSecret")
        if not channel.signature:
            return SmsSendResult(False, "aliyun 渠道未配置短信签名")

        # 1. 业务参数（key 升序），RPC 接口 query 拼在 URL 上、body 为空
        query = {
            "PhoneNumbers": mobile,
            "SignName": channel.signature,
            "TemplateCode": api_template_id,
            "TemplateParam": json.dumps(params or {}, ensure_ascii=False, separators=(",", ":")),
        }
        canonical_query = "&".join(f"{_percent_code(key)}={_percent_code(query[key])}" for key in sorted(query))

        # 2. 空请求体的哈希
        hashed_payload = _sha256_hex("")

        # 3. 规范化请求头（host + x-acs-*）
        date = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
        headers = {
            "host": self.HOST,
            "x-acs-version": self.VERSION,
            "x-acs-action": "SendSms",
            "x-acs-date": date,
            "x-acs-signature-nonce": str(uuid.uuid4()),
            "x-acs-content-sha256": hashed_payload,
        }
        sign_keys = sorted(headers)
        canonical_headers = "".join(f"{key}:{headers[key].strip()}\n" for key in sign_keys)
        signed_headers = ";".join(sign_keys)

        # 4. 计算 Authorization 签名
        canonical_request = "\n".join(["POST", "/", canonical_query, canonical_headers, signed_headers, hashed_payload])
        string_to_sign = "ACS3-HMAC-SHA256\n" + _sha256_hex(canonical_request)
        signature = _hmac256(channel.api_secret.encode("utf-8"), string_to_sign).hex()
        headers["Authorization"] = (
            f"ACS3-HMAC-SHA256 Credential={channel.api_key}, SignedHeaders={signed_headers}, Signature={signature}"
        )

        # 5. 发起请求
        async with httpx.AsyncClient(timeout=15) as client:
            res = await client.post(f"https://{self.HOST}/?{canonical_query}", headers=headers, content="")
        data = _safe_json(res)
        if data.get("Code") == "OK":
            return SmsSendResult(True)
        return SmsSendResult(False, f"{data.get('Code') or res.status_code}: {data.get('Message') or '阿里云短信发送失败'}")


# 腾讯云短信（签名方法 v3，TC3-HMAC-SHA256）
# 渠道字段：apiKey="secretId sdkAppId"（沿用芋道约定，避免改表结构），apiSecret=SecretKey，signature=SignName；模板 apiTemplateId=TemplateId
class _TencentSender:
    HOST = "sms.tencentcloudapi.com"
    VERSION = "2021-01-11"
    REGION = "ap-guangzhou"

    async def send(self, channel: SmsChannel, mobile: str, content: str, api_template_id: str, params: dict) -> SmsSendResult:
        parts = (channel.api_key or "").strip().split()
        secret_id = parts[0] if len(parts) > 0 else ""
        sdk_app_id = parts[1] if len(parts) > 1 else ""
        if not secret_id or not sdk_app_id:
            return SmsSendResult(False, 'tencent 渠道 apiKey 需配置为 "secretId sdkAppId"')
        if not channel.api_secret:
            return SmsSendResult(False, "tencent 渠道未配置 apiSecret")

        # 1. 请求体（TemplateParamSet 按顺序取参数值）
        action = "SendSms"
        body = {
            "PhoneNumberSet": [mobile],
            "SmsSdkAppId": sdk_app_id,
            "SignName": channel.signature,
            "TemplateId": api_template_id,
            "TemplateParamSet": [str(value) for value in (params or {}).values()],
        }
        body_json = json.dumps(body, ensure_ascii=False, separators=(",", ":"))

        # 2. 规范化请求与签名
        timestamp = int(datetime.now(timezone.utc).timestamp())
        date = datetime.fromtimestamp(timestamp, timezone.utc).strftime("%Y-%m-%d")
        canonical_headers = f"content-type:application/json; charset=utf-8\nhost:{self.HOST}\nx-tc-action:{action.lower()}\n"
        signed_headers = "content-type;host;x-tc-action"
        canonical_request = "\n".join(["POST", "/", "", canonical_headers, signed_headers, _sha256_hex(body_json)])
        credential_scope = f"{date}/sms/tc3_request"
        string_to_sign = f"TC3-HMAC-SHA256\n{timestamp}\n{credential_scope}\n{_sha256_hex(canonical_request)}"

        secret_date = _hmac256(("TC3" + channel.api_secret).encode("utf-8"), date)
        secret_service = _hmac256(secret_date, "sms")
        secret_signing = _hmac256(secret_service, "tc3_request")
        signature = _hmac256(secret_signing, string_to_sign).hex()

        # 3. 发起请求
        headers = {
            "Content-Type": "application/json; charset=utf-8",
            "Host": self.HOST,
            "X-TC-Action": action,
            "X-TC-Timestamp": str(timestamp),
            "X-TC-Version": self.VERSION,
            "X-TC-Region": self.REGION,
            "Authorization": (
                f"TC3-HMAC-SHA256 Credential={secret_id}/{credential_scope}, "
                f"SignedHeaders={signed_headers}, Signature={signature}"
            ),
        }
        async with httpx.AsyncClient(timeout=15) as client:
            res = await client.post(f"https://{self.HOST}", headers=headers, content=body_json)
        data = _safe_json(res)
        response = data.get("Response") or {}
        if response.get("Error"):
            return SmsSendResult(False, f"{response['Error'].get('Code')}: {response['Error'].get('Message')}")
        send_status_set = response.get("SendStatusSet") or []
        send_status = send_status_set[0] if send_status_set else None
        if send_status and send_status.get("Code") == "Ok":
            return SmsSendResult(True)
        if send_status:
            return SmsSendResult(False, f"{send_status.get('Code')}: {send_status.get('Message')}")
        return SmsSendResult(False, "腾讯云短信发送失败")


# 未实现渠道
class _UnsupportedSender:
    def __init__(self, code: str):
        self.code = code

    async def send(self, channel: SmsChannel, mobile: str, content: str, api_template_id: str, params: dict) -> SmsSendResult:
        return SmsSendResult(False, f"短信渠道[{self.code}]暂未实现，请使用 debug/http/aliyun/tencent 或扩展 sms_sender")


# httpx 响应安全转 json（解析失败返回空 dict，对齐 NestJS .catch(() => ({}))）
def _safe_json(res: httpx.Response) -> dict:
    try:
        return res.json()
    except Exception:
        return {}


# 工厂：按渠道编码取发送器
def create_sms_sender(code: str):
    if code == "http":
        return _HttpSender()
    if code == "debug":
        return _DebugSender()
    if code == "aliyun":
        return _AliyunSender()
    if code == "tencent":
        return _TencentSender()
    return _UnsupportedSender(code)
