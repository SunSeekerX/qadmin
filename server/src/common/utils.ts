import { Logger } from '@nestjs/common'
import { networkInterfaces } from 'os'

// ========== SnowFlake ==========

/**
 * 雪花 id 算法
 *
 * Twitter_Snowflake
 *
 * SnowFlake的结构如下(共64bits，每部分用-分开):
 *   0 - 0000000000 0000000000 0000000000 0000000000 0 - 00000 - 00000 - 000000000000
 *   |   ----------------------|----------------------   --|--   --|--   -----|------
 * 1bit不用                41bit 时间戳                  数据标识id 机器id     序列号id
 */
export class SnowFlake {
  twepoch: bigint
  workerIdBits: bigint
  dataCenterIdBits: bigint
  sequenceBits: bigint
  maxWorkerId: bigint
  maxDataCenterId: bigint
  sequenceMask: bigint
  workerIdShift: bigint
  dataCenterIdShift: bigint
  timestampLeftShift: bigint
  sequence: bigint
  lastTimestamp: bigint
  workerId: bigint
  dataCenterId: bigint

  constructor(workerId: bigint, dataCenterId: bigint) {
    // 开始时间截 (2022-07-30)
    this.twepoch = 1659151940881n

    this.workerIdBits = 5n
    this.dataCenterIdBits = 5n
    this.sequenceBits = 12n

    this.maxWorkerId = -1n ^ (-1n << this.workerIdBits)
    this.maxDataCenterId = -1n ^ (-1n << this.dataCenterIdBits)
    this.sequenceMask = -1n ^ (-1n << this.sequenceBits)

    this.workerIdShift = this.sequenceBits
    this.dataCenterIdShift = this.sequenceBits + this.workerIdBits
    this.timestampLeftShift = this.dataCenterIdShift + this.dataCenterIdBits

    this.sequence = 0n
    this.lastTimestamp = -1n

    const { maxWorkerId, maxDataCenterId } = this
    if (workerId > maxWorkerId || workerId < 0n) {
      throw new Error(`workerId can't be greater than ${maxWorkerId} or less than 0`)
    }
    if (dataCenterId > maxDataCenterId || dataCenterId < 0n) {
      throw new Error(`dataCenterId can't be greater than ${maxDataCenterId} or less than 0`)
    }
    this.workerId = workerId
    this.dataCenterId = dataCenterId
    return this
  }

  nextId(): bigint {
    let timestamp = this.timeGen()
    const diff = timestamp - this.lastTimestamp
    if (diff < 0n) {
      throw new Error(`Clock moved backwards. Refusing to generate id for ${-diff} milliseconds`)
    }

    if (diff === 0n) {
      this.sequence = (this.sequence + 1n) & this.sequenceMask
      if (this.sequence === 0n) {
        timestamp = this.tilNextMillis(this.lastTimestamp)
      }
    } else {
      this.sequence = 0n
    }

    this.lastTimestamp = timestamp

    return (
      ((timestamp - this.twepoch) << this.timestampLeftShift) |
      (this.dataCenterId << this.dataCenterIdShift) |
      (this.workerId << this.workerIdShift) |
      this.sequence
    )
  }

  tilNextMillis(lastTimestamp) {
    let timestamp = this.timeGen()
    while (timestamp <= lastTimestamp) {
      timestamp = this.timeGen()
    }
    return timestamp
  }

  timeGen() {
    return BigInt(+new Date())
  }
}

// ========== genId ==========

const idWorker = new SnowFlake(1n, 1n)

/**
 * 获取雪花id
 */
export const genId = (): string => idWorker.nextId().toString()

// ========== guid ==========

/**
 * 来源：https://www.jianshu.com/p/fdbf293d0a85
 * @param { Number } len uuid 长度
 * @param { Number } radix 基数
 */
export const guid = (len = 32, radix = 16): string => {
  const chars = '0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ'.split('')
  const uuid = []
  let i = 0
  radix = radix || chars.length

  if (len) {
    for (i = 0; i < len; i++) uuid[i] = chars[0 | (Math.random() * radix)]
  } else {
    let r
    uuid[8] = uuid[13] = uuid[18] = uuid[23] = '-'
    uuid[14] = '4'
    for (i = 0; i < 36; i++) {
      if (!uuid[i]) {
        r = 0 | (Math.random() * 16)
        uuid[i] = chars[i === 19 ? (r & 0x3) | 0x8 : r]
      }
    }
  }

  return uuid.join('')
}

// ========== isValidValue ==========

/**
 * 检查一个给定的值是否有效（不为 null,或者 undefined）
 */
export const isValidValue = (val: unknown): boolean => {
  const emptyList = [null, undefined]
  return !emptyList.includes(val)
}

// ========== getLocalIpAddresses ==========

export const getLocalIpAddresses = (): string[] => {
  let interfaces: ReturnType<typeof networkInterfaces>
  try {
    interfaces = networkInterfaces()
  } catch (e) {
    Logger.warn(`[utils] 读取本机网卡失败，回退空列表: ${e instanceof Error ? (e.stack || e.message) : String(e)}`, 'Utils')
    return []
  }
  const addresses: string[] = []

  for (const iface of Object.values(interfaces)) {
    if (Array.isArray(iface)) {
      for (const info of iface) {
        if (!info.internal && info.family === 'IPv4') {
          addresses.push(info.address)
        }
      }
    }
  }

  return addresses
}

// ========== formatDate ==========

export const formatDate = (date: Date) => {
  const year = date.getFullYear()
  const month = String(date.getMonth() + 1).padStart(2, '0')
  const day = String(date.getDate()).padStart(2, '0')
  const hours = String(date.getHours()).padStart(2, '0')
  const minutes = String(date.getMinutes()).padStart(2, '0')
  const seconds = String(date.getSeconds()).padStart(2, '0')
  return `${year}-${month}-${day} ${hours}:${minutes}:${seconds}`
}

// ========== convertIPFStoHTTPS ==========

export const convertIPFStoHTTPS = (ipfsUrl: string) => {
  if (ipfsUrl.startsWith('ipfs://')) {
    const gatewayUrl = 'https://ipfs.io/ipfs/'
    const ipfsHash = ipfsUrl.replace('ipfs://', '')
    const httpsUrl = gatewayUrl + ipfsHash
    return httpsUrl
  }
  return ipfsUrl
}

// ========== getJSONFromURL ==========

export const getJSONFromURL = async (url: string) => {
  try {
    const response = await fetch(url)
    if (response.ok) {
      const json = await response.json()
      return json
    } else {
      throw new Error('Network response was not ok.')
    }
  } catch (error) {
    Logger.warn(`getJSONFromURL failed: ${error instanceof Error ? (error.stack || error.message) : String(error)}`, 'Utils')
  }
}

// ========== extractFilename ==========

export const extractFilename = (urlString: string) => {
  const url = new URL(urlString)
  const pathname = url.pathname
  return pathname.split('/').pop()
}

// ========== getFormattedTimestamp ==========

export const getFormattedTimestamp = () => {
  const now = new Date()

  const year = now.getFullYear()
  const month = (now.getMonth() + 1).toString().padStart(2, '0')
  const day = now.getDate().toString().padStart(2, '0')
  const hours = now.getHours().toString().padStart(2, '0')
  const minutes = now.getMinutes().toString().padStart(2, '0')
  const seconds = now.getSeconds().toString().padStart(2, '0')
  const milliseconds = now.getMilliseconds().toString().padStart(3, '0')

  return `${year}${month}${day}-${hours}${minutes}${seconds}-${milliseconds}`
}

// ========== getFileExtension ==========

export const getFileExtension = (filename: string) => {
  // 确保filename是一个字符串
  if (typeof filename !== 'string') {
    throw new Error('filename must be a string.')
  }

  // 查找最后一个点的位置
  const lastDotIndex = filename.lastIndexOf('.')

  // 如果没有点，或者点是文件名的第一个字符（可能是一个隐藏文件），则没有后缀名
  if (lastDotIndex === -1 || lastDotIndex === 0) {
    return ''
  }

  // 提取并返回扩展名
  return filename.substring(lastDotIndex + 1)
}
