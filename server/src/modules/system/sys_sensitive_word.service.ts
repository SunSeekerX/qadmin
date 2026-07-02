import { Injectable, OnModuleInit } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { FindOptionsWhere, In, Like, Repository } from 'typeorm'

import { PaginatedDto } from 'src/common/base_dto'
import { ApiException } from 'src/common/types'
import * as dtos from './system.dto'
import { SysSensitiveWord } from './system.entities'

// ========== 纯函数：DFA trie 构建与匹配 ==========

interface TrieNode {
  children: Map<string, TrieNode>
  end: boolean
}

const buildTrie = (words: string[]): TrieNode => {
  const root: TrieNode = { children: new Map(), end: false }
  for (const word of words) {
    if (!word) continue
    let node = root
    for (const char of word) {
      if (!node.children.has(char)) node.children.set(char, { children: new Map(), end: false })
      node = node.children.get(char)
    }
    node.end = true
  }
  return root
}

// 返回文本命中的敏感词（去重）
const matchAll = (root: TrieNode, text: string): string[] => {
  const found = new Set<string>()
  for (let i = 0; i < text.length; i++) {
    let node = root
    let j = i
    while (j < text.length && node.children.has(text[j])) {
      node = node.children.get(text[j])
      j++
      if (node.end) found.add(text.slice(i, j))
    }
  }
  return [...found]
}

// 将命中的敏感词替换为掩码字符
const replaceAll = (root: TrieNode, text: string, maskChar: string): string => {
  const chars = text.split('')
  for (let i = 0; i < text.length; i++) {
    let node = root
    let j = i
    let lastEnd = -1
    while (j < text.length && node.children.has(text[j])) {
      node = node.children.get(text[j])
      j++
      if (node.end) lastEnd = j
    }
    for (let k = i; k < lastEnd; k++) chars[k] = maskChar
  }
  return chars.join('')
}

// ========== Service ==========

@Injectable()
export class SensitiveWordService implements OnModuleInit {
  // L1 进程内 DFA，启用词低频变更，本实例写后即重建；多实例靠各自写或重启自愈（可接 Pub/Sub 精细化）
  private trie: TrieNode = buildTrie([])

  constructor(@InjectRepository(SysSensitiveWord) private readonly wordRepository: Repository<SysSensitiveWord>) {}

  async onModuleInit() {
    await this.reload()
  }

  /* 从 DB 重建内存 DFA */
  async reload() {
    const rows = await this.wordRepository.find({ select: { word: true }, where: { status: '0' } })
    this.trie = buildTrie(rows.map((row) => row.word))
  }

  /* 返回文本命中的敏感词列表 */
  validate(text: string): string[] {
    if (!text) return []
    return matchAll(this.trie, text)
  }

  /* 文本是否合规（无敏感词） */
  isValid(text: string): boolean {
    return this.validate(text).length === 0
  }

  /* 将敏感词替换为掩码 */
  replace(text: string, maskChar = '*'): string {
    if (!text) return text
    return replaceAll(this.trie, text, maskChar)
  }

  async add(dto: dtos.ReqAddSysSensitiveWordDto) {
    const word = Object.assign(new SysSensitiveWord(), dto)
    word.createTime = word.updateTime = new Date()
    await this.wordRepository.save(word)
    await this.reload()
  }

  async update(dto: dtos.ReqUpdateSysSensitiveWordDto) {
    const exist = await this.wordRepository.findOneBy({ id: dto.id })
    if (!exist) throw new ApiException('敏感词不存在')
    await this.wordRepository.update({ id: dto.id }, { word: dto.word, status: dto.status, updateTime: new Date() })
    await this.reload()
  }

  async delete(idArr: number[]) {
    await this.wordRepository.delete({ id: In(idArr) })
    await this.reload()
  }

  async list(dto: dtos.ReqSysSensitiveWordListDto): Promise<PaginatedDto<SysSensitiveWord>> {
    const where: FindOptionsWhere<SysSensitiveWord> = {}
    if (dto.word) where.word = Like(`%${dto.word}%`)
    if (dto.status) where.status = dto.status
    const result = await this.wordRepository.findAndCount({ where, order: { createTime: 1 }, skip: dto.skip, take: dto.take })
    return { rows: result[0], total: result[1] }
  }

  findById(id: number) {
    return this.wordRepository.findOneBy({ id })
  }
}
