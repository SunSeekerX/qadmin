require 'zlib'

# 最小 ZIP 写入器：STORE 方法（不压缩）+ CRC32，纯 Ruby 拼字节，无 rubyzip 依赖
# 仅满足 gen 批量导出打包需求；文件名 UTF-8（置 general purpose bit 11）
module ZipWriter
  module_function

  # files: { 相对路径 => 内容字符串 }，返回 zip 二进制串
  def build(files)
    entries = []
    central = +''
    body = +''.b
    files.each do |name, content|
      data = content.to_s.b
      name_bytes = name.to_s.b
      crc = Zlib.crc32(data)
      size = data.bytesize
      offset = body.bytesize

      # local file header（version 20，flag bit11 UTF-8，method 0 STORE，无时间戳）
      body << [0x04034b50, 20, 0x0800, 0, 0, 0, crc, size, size, name_bytes.bytesize, 0].pack('VvvvvvVVVvv')
      body << name_bytes
      body << data

      entries << { name: name_bytes, crc: crc, size: size, offset: offset }
    end

    entries.each do |e|
      # central directory header
      central << [
        0x02014b50, 20, 20, 0x0800, 0, 0, 0, e[:crc], e[:size], e[:size],
        e[:name].bytesize, 0, 0, 0, 0, 0, e[:offset]
      ].pack('VvvvvvvVVVvvvvvVV')
      central << e[:name]
    end

    cd_offset = body.bytesize
    cd_size = central.bytesize
    eocd = [0x06054b50, 0, 0, entries.length, entries.length, cd_size, cd_offset, 0].pack('VvvvvVVv')
    body + central + eocd
  end
end
