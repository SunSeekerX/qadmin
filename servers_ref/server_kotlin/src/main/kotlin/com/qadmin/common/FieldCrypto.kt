package com.qadmin.common

import com.qadmin.config.AppProps
import org.slf4j.LoggerFactory
import org.springframework.stereotype.Component
import java.security.MessageDigest
import java.security.SecureRandom
import java.util.Base64
import javax.crypto.Cipher
import javax.crypto.spec.GCMParameterSpec
import javax.crypto.spec.SecretKeySpec

// 字段级加密 AES-256-GCM（对齐 NestJS crypto.ts）：key=SHA-256(fieldEncryptKey)，
// 输出 base64(iv[12] ++ authTag[16] ++ ciphertext)。解密失败原样返回（兼容历史明文）。
// 本项目私有、管理后台允许显示完整凭据，业务模块密钥默认明文存储；本工具供需要时使用。
@Component
class FieldCrypto(appProps: AppProps) {
    private val log = LoggerFactory.getLogger(javaClass)
    private val key = SecretKeySpec(MessageDigest.getInstance("SHA-256").digest(appProps.fieldEncryptKey.toByteArray(Charsets.UTF_8)), "AES")
    private val random = SecureRandom()
    private val IV_LEN = 12
    private val TAG_LEN = 16

    fun encrypt(plain: String): String {
        val iv = ByteArray(IV_LEN).also { random.nextBytes(it) }
        val cipher = Cipher.getInstance("AES/GCM/NoPadding")
        cipher.init(Cipher.ENCRYPT_MODE, key, GCMParameterSpec(TAG_LEN * 8, iv))
        val ctWithTag = cipher.doFinal(plain.toByteArray(Charsets.UTF_8)) // [ciphertext][tag]
        val ct = ctWithTag.copyOfRange(0, ctWithTag.size - TAG_LEN)
        val tag = ctWithTag.copyOfRange(ctWithTag.size - TAG_LEN, ctWithTag.size)
        return Base64.getEncoder().encodeToString(iv + tag + ct) // 对齐 NestJS: iv++tag++ct
    }

    fun decrypt(encoded: String): String {
        return try {
            val raw = Base64.getDecoder().decode(encoded)
            val iv = raw.copyOfRange(0, IV_LEN)
            val tag = raw.copyOfRange(IV_LEN, IV_LEN + TAG_LEN)
            val ct = raw.copyOfRange(IV_LEN + TAG_LEN, raw.size)
            val cipher = Cipher.getInstance("AES/GCM/NoPadding")
            cipher.init(Cipher.DECRYPT_MODE, key, GCMParameterSpec(TAG_LEN * 8, iv))
            String(cipher.doFinal(ct + tag), Charsets.UTF_8) // 还原 Java 期望的 [ct][tag]
        } catch (e: Exception) {
            log.warn("字段解密失败", e)
            encoded // 历史明文或换密钥：原样返回
        }
    }
}
