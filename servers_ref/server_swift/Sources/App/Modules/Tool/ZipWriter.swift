import Foundation

// 最小 ZIP 写入器（STORE 方法，不压缩）+ CRC32。代码生成 batchGenCode 下载用。
// 产物体积小、纯文本，STORE 足够；避免引入压缩依赖。对齐 NestJS archiver 的「多文件打一个 zip」语义。
struct ZipWriter {
    private struct Entry {
        let name: String
        let data: [UInt8]
        let crc: UInt32
        let offset: UInt32
    }

    private var buffer: [UInt8] = []
    private var entries: [Entry] = []

    // 追加一个文件（name 为 zip 内相对路径，POSIX 斜杠）
    mutating func append(name: String, content: String) {
        let nameBytes = Array(name.utf8)
        let dataBytes = Array(content.utf8)
        let crc = ZipWriter.crc32(dataBytes)
        let offset = UInt32(buffer.count)
        // local file header (signature 0x04034b50)
        buffer.append(contentsOf: [0x50, 0x4b, 0x03, 0x04])
        buffer.append(contentsOf: u16(20))            // version needed
        buffer.append(contentsOf: u16(0))             // flags
        buffer.append(contentsOf: u16(0))             // method 0 = store
        buffer.append(contentsOf: u16(0))             // mod time
        buffer.append(contentsOf: u16(0))             // mod date
        buffer.append(contentsOf: u32(crc))           // crc32
        buffer.append(contentsOf: u32(UInt32(dataBytes.count))) // compressed size
        buffer.append(contentsOf: u32(UInt32(dataBytes.count))) // uncompressed size
        buffer.append(contentsOf: u16(UInt16(nameBytes.count))) // name length
        buffer.append(contentsOf: u16(0))             // extra length
        buffer.append(contentsOf: nameBytes)
        buffer.append(contentsOf: dataBytes)
        entries.append(Entry(name: name, data: dataBytes, crc: crc, offset: offset))
    }

    // 收尾：写中央目录 + EOCD，返回完整 zip 字节
    mutating func finalize() -> [UInt8] {
        let centralStart = UInt32(buffer.count)
        for entry in entries {
            let nameBytes = Array(entry.name.utf8)
            buffer.append(contentsOf: [0x50, 0x4b, 0x01, 0x02]) // central dir signature
            buffer.append(contentsOf: u16(20))            // version made by
            buffer.append(contentsOf: u16(20))            // version needed
            buffer.append(contentsOf: u16(0))             // flags
            buffer.append(contentsOf: u16(0))             // method
            buffer.append(contentsOf: u16(0))             // mod time
            buffer.append(contentsOf: u16(0))             // mod date
            buffer.append(contentsOf: u32(entry.crc))     // crc32
            buffer.append(contentsOf: u32(UInt32(entry.data.count))) // compressed size
            buffer.append(contentsOf: u32(UInt32(entry.data.count))) // uncompressed size
            buffer.append(contentsOf: u16(UInt16(nameBytes.count)))  // name length
            buffer.append(contentsOf: u16(0))             // extra length
            buffer.append(contentsOf: u16(0))             // comment length
            buffer.append(contentsOf: u16(0))             // disk number start
            buffer.append(contentsOf: u16(0))             // internal attrs
            buffer.append(contentsOf: u32(0))             // external attrs
            buffer.append(contentsOf: u32(entry.offset))  // local header offset
            buffer.append(contentsOf: nameBytes)
        }
        let centralSize = UInt32(buffer.count) - centralStart
        // EOCD (signature 0x06054b50)
        buffer.append(contentsOf: [0x50, 0x4b, 0x05, 0x06])
        buffer.append(contentsOf: u16(0))                 // disk number
        buffer.append(contentsOf: u16(0))                 // disk with central dir
        buffer.append(contentsOf: u16(UInt16(entries.count))) // entries on this disk
        buffer.append(contentsOf: u16(UInt16(entries.count))) // total entries
        buffer.append(contentsOf: u32(centralSize))       // central dir size
        buffer.append(contentsOf: u32(centralStart))      // central dir offset
        buffer.append(contentsOf: u16(0))                 // comment length
        return buffer
    }

    private func u16(_ v: UInt16) -> [UInt8] { [UInt8(v & 0xff), UInt8((v >> 8) & 0xff)] }
    private func u32(_ v: UInt32) -> [UInt8] { [UInt8(v & 0xff), UInt8((v >> 8) & 0xff), UInt8((v >> 16) & 0xff), UInt8((v >> 24) & 0xff)] }

    // CRC32（IEEE 多项式 0xEDB88320），按需计算
    private static let crcTable: [UInt32] = {
        var table = [UInt32](repeating: 0, count: 256)
        for i in 0..<256 {
            var c = UInt32(i)
            for _ in 0..<8 {
                c = (c & 1) != 0 ? (0xEDB88320 ^ (c >> 1)) : (c >> 1)
            }
            table[i] = c
        }
        return table
    }()

    static func crc32(_ bytes: [UInt8]) -> UInt32 {
        var crc: UInt32 = 0xFFFFFFFF
        for b in bytes {
            crc = crcTable[Int((crc ^ UInt32(b)) & 0xff)] ^ (crc >> 8)
        }
        return crc ^ 0xFFFFFFFF
    }
}
