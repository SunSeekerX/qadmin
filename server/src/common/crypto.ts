import * as crypto from 'crypto'
import { Logger } from '@nestjs/common'

import { env } from './env'

// 字段级 AES-256-GCM 加密，等价芋道 @FieldEncrypt
// 用法：@Column({ transformer: encryptedColumn }) 标在需密文落库的敏感字段
// 局限：随机 IV 保证语义安全，但同一明文每次密文不同，故加密列不可按值 WHERE 查询

const ALGORITHM = 'aes-256-gcm'
const cryptoLog = new Logger('Crypto')

// 由 FIELD_ENCRYPT_KEY 派生 32 字节密钥
const getKey = (): Buffer => {
  const secret = env.fieldEncryptKey
  if (!secret) throw new Error('未配置 FIELD_ENCRYPT_KEY，无法使用字段加密')
  return crypto.createHash('sha256').update(secret).digest()
}

// 加密：返回 base64(iv[12] + authTag[16] + 密文)
export const encryptField = (plain: string): string => {
  if (plain === null || plain === undefined || plain === '') return plain
  const iv = crypto.randomBytes(12)
  const cipher = crypto.createCipheriv(ALGORITHM, getKey(), iv)
  const encrypted = Buffer.concat([cipher.update(String(plain), 'utf8'), cipher.final()])
  const authTag = cipher.getAuthTag()
  return Buffer.concat([iv, authTag, encrypted]).toString('base64')
}

// 解密：解析失败（历史明文/密钥变更）原样返回并打印堆栈
export const decryptField = (stored: string): string => {
  if (stored === null || stored === undefined || stored === '') return stored
  try {
    const raw = Buffer.from(stored, 'base64')
    const iv = raw.subarray(0, 12)
    const authTag = raw.subarray(12, 28)
    const encrypted = raw.subarray(28)
    const decipher = crypto.createDecipheriv(ALGORITHM, getKey(), iv)
    decipher.setAuthTag(authTag)
    return Buffer.concat([decipher.update(encrypted), decipher.final()]).toString('utf8')
  } catch (e) {
    cryptoLog.warn(e instanceof Error ? (e.stack || e.message) : String(e))
    return stored
  }
}

// TypeORM 列 transformer：写入加密、读取解密
export const encryptedColumn = {
  to: (value: string) => encryptField(value),
  from: (value: string) => decryptField(value),
}
