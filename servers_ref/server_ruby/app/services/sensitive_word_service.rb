# 敏感词服务：CRUD + 文本检测/替换。逐行对齐 NestJS SensitiveWordService
# 表名无前缀：sensitive_word（无 tenant_id）
# L1 进程内 DFA trie，启用词低频变更，本实例写后即重建；多实例靠各自写或重启自愈
class SensitiveWordService
  class << self
    # 进程内 DFA（首次访问时从 DB 懒加载，对齐 NestJS onModuleInit reload）
    def trie
      @trie ||= reload
    end

    # 从 DB 重建内存 DFA（status='0' 启用词），返回新 trie
    def reload
      words = SensitiveWord.where(status: '0').pluck(:word)
      @trie = build_trie(words)
    end

    # 返回文本命中的敏感词列表（去重）
    def validate(text)
      return [] if text.nil? || text.empty?

      match_all(trie, text)
    end

    # 文本是否合规（无敏感词）
    def valid?(text)
      validate(text).empty?
    end

    # 将敏感词替换为掩码
    def replace(text, mask_char = '*')
      return text if text.nil? || text.empty?

      replace_all(trie, text, mask_char)
    end

    def add(dto)
      now = Time.now.utc
      SensitiveWord.new(word: dto['word'], status: dto['status'], remark: dto['remark'],
                        create_time: now, update_time: now).save!
      reload
    end

    def update(dto)
      exist = SensitiveWord.where(id: dto['id']).first
      raise ApiException.new('敏感词不存在') if exist.nil?

      SensitiveWord.where(id: dto['id']).update_all(word: dto['word'], status: dto['status'], update_time: Time.now.utc)
      reload
    end

    def delete(id_arr)
      ids = id_arr.map(&:to_i).select(&:positive?)
      SensitiveWord.where(id: ids).delete_all unless ids.empty?
      reload
    end

    def list(word: nil, status: nil, offset: 0, limit: 0)
      q = SensitiveWord.all
      q = q.where('word LIKE ?', "%#{word}%") if word && !word.empty?
      q = q.where(status: status) if status && !status.empty?
      total = q.count
      q = q.order(create_time: :asc)
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| word_row(r) }, total]
    end

    def find_by_id(id)
      row = SensitiveWord.where(id: id).first
      row ? word_row(row) : nil
    end

    private

    # ========== 纯函数：DFA trie 构建与匹配 ==========

    def build_trie(words)
      root = { children: {}, end: false }
      words.each do |word|
        next if word.nil? || word.empty?

        node = root
        word.each_char do |char|
          node[:children][char] ||= { children: {}, end: false }
          node = node[:children][char]
        end
        node[:end] = true
      end
      root
    end

    # 返回文本命中的敏感词（去重）
    def match_all(root, text)
      found = []
      chars = text.chars
      chars.each_index do |i|
        node = root
        j = i
        while j < chars.length && node[:children].key?(chars[j])
          node = node[:children][chars[j]]
          j += 1
          found << chars[i...j].join if node[:end]
        end
      end
      found.uniq
    end

    # 将命中的敏感词替换为掩码字符（最长匹配）
    def replace_all(root, text, mask_char)
      chars = text.chars
      i = 0
      while i < chars.length
        node = root
        j = i
        last_end = -1
        while j < chars.length && node[:children].key?(chars[j])
          node = node[:children][chars[j]]
          j += 1
          last_end = j if node[:end]
        end
        (i...last_end).each { |k| chars[k] = mask_char } if last_end > i
        i += 1
      end
      chars.join
    end

    def word_row(r)
      {
        'id' => r.id, 'word' => r.word, 'status' => r.status,
        'createTime' => r.create_time, 'updateTime' => r.update_time,
        'createBy' => r.create_by, 'updateBy' => r.update_by, 'remark' => r.remark
      }
    end
  end
end
