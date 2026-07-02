package com.qadmin.common

import java.security.SecureRandom

import org.springframework.security.crypto.bcrypt.BCrypt

object Crypto {
    private val random = SecureRandom()

    fun hashBcrypt(password: String): String = BCrypt.hashpw(password, BCrypt.gensalt())

    // hash 为空视为鉴权失败（对齐 NestJS bcrypt.compare 对空 hash 返回 false，不抛异常）
    fun checkBcrypt(password: String, hashed: String?): Boolean =
        !hashed.isNullOrBlank() && BCrypt.checkpw(password, hashed)

    // nanoid（默认 21 位，标准 urlAlphabet）。用于 salt / sessionId / 验证码 uuid。
    // salt 仅本端新建用户时生成，存库后各端读库计算 md5，字符集不影响跨端登录。
    private const val URL_ALPHABET =
        "useandom-26T198340PX75pxJACKVERYMINDBUSHWOLF_GQZbfghjklqvwyzrict"

    fun nanoid(size: Int = 21): String {
        val sb = StringBuilder(size)
        repeat(size) { sb.append(URL_ALPHABET[random.nextInt(URL_ALPHABET.length)]) }
        return sb.toString()
    }

    // sessionId：randomUUID 去横线取前 12 位（对齐 NestJS sid 生成）
    fun sessionId(): String = nanoid(12)

    // 分布式锁 token：16 字节随机 hex（对齐三端）
    fun lockToken(): String {
        val b = ByteArray(16)
        random.nextBytes(b)
        val sb = StringBuilder(32)
        for (x in b) sb.append("%02x".format(x))
        return sb.toString()
    }
}
