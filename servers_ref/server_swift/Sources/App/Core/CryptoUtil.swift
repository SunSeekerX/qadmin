import Crypto
import Foundation
import Logging

// 字段级 AES-256-GCM 加密 —— 逐字对齐跨后端契约 server/src/common/crypto.ts。
// 算法 aes-256-gcm；密钥 = SHA256(FIELD_ENCRYPT_KEY) 取 32 字节。
// 存储格式 base64( iv[12] + authTag[16] + 密文 )；空串/nil 原样返回；解密失败原样返回并打印堆栈。
//
// 现状对齐（与 PASS 的 server_cpp 一致）：NestJS 真值源对敏感列实际未启用列加密
// （@Sensitive(password) 只做出参打码，init.sql 种子为明文）。多套后端共享同一 MySQL，
// 若一端写密文其它端无法解密。故本工具按契约提供，敏感列当前走「明文落库 + 出参打码」
// （见 SensitiveUtil），与 NestJS @Sensitive 行为一致。
enum CryptoUtil {
    // 由 FIELD_ENCRYPT_KEY 派生 32 字节密钥（SHA256）
    private static func deriveKey() -> SymmetricKey {
        let secret = Env.shared.fieldEncryptKey
        if secret.isEmpty { fatalError("未配置 FIELD_ENCRYPT_KEY，无法使用字段加密") }
        let digest = SHA256.hash(data: Data(secret.utf8))
        return SymmetricKey(data: Data(digest))
    }

    // 加密：返回 base64(iv[12] + authTag[16] + 密文)；空串原样返回
    static func encryptField(_ plain: String) -> String {
        if plain.isEmpty { return plain }
        do {
            let nonce = AES.GCM.Nonce()  // 12 字节随机 IV
            let sealed = try AES.GCM.seal(Data(plain.utf8), using: deriveKey(), nonce: nonce)
            var out = Data()
            out.append(contentsOf: nonce)            // iv[12]
            out.append(sealed.tag)                   // authTag[16]
            out.append(sealed.ciphertext)            // 密文
            return out.base64EncodedString()
        } catch {
            Logger(label: "CryptoUtil").error("\(error)")
            return plain
        }
    }

    // 解密：解析失败（历史明文/密钥变更）原样返回并打印堆栈
    static func decryptField(_ stored: String) -> String {
        if stored.isEmpty { return stored }
        guard let raw = Data(base64Encoded: stored), raw.count > 28 else { return stored }
        do {
            let iv = raw.subdata(in: 0..<12)
            let tag = raw.subdata(in: 12..<28)
            let ciphertext = raw.subdata(in: 28..<raw.count)
            let box = try AES.GCM.SealedBox(nonce: AES.GCM.Nonce(data: iv), ciphertext: ciphertext, tag: tag)
            let decrypted = try AES.GCM.open(box, using: deriveKey())
            return String(decoding: decrypted, as: UTF8.self)
        } catch {
            Logger(label: "CryptoUtil").error("\(error)")
            return stored
        }
    }
}

// 数据脱敏 —— 对齐 NestJS server/src/common/sensitive.ts。
// 敏感列（mail_account.password / sms_channel.api_key·api_secret / social_client.client_secret）
// 出参打码为 "******"（@Sensitive(password)）；编辑提交回传打码值或留空时视为"不修改"保持原值。
enum SensitiveUtil {
    // password 类型打码：非空恒返回固定 "******"（对齐 NestJS maskRules[password]）
    static func maskPassword(_ value: String?) -> String {
        guard let value, !value.isEmpty else { return value ?? "" }
        return "******"
    }

    // 出参已打码后，编辑提交可能回传打码值(纯 * 串)或留空：此时视为"不修改"
    static func isMaskedOrEmpty(_ value: String?) -> Bool {
        guard let value, !value.isEmpty else { return true }
        return value.allSatisfy { $0 == "*" }
    }
}
