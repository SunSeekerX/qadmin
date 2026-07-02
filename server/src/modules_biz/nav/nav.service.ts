import { Injectable, NotFoundException } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { Repository, In } from 'typeorm'

import { PaginationDto } from 'src/common/base_dto'
import { Category, Website } from './nav.entities'
import * as dtoMod from './nav.dto'

// 拦截指向本机/内网/云元数据的 host，防 SSRF（按字面量判断，不做 DNS 解析）
// [人工决策-2026-06-15 11:57:21] SSRF 仅字面量黑名单+超时的轻量防护，不上 DNS解析+IP pin：本接口后台管理员低频、前端未引用，威胁有限。已知残留：IPv6 mapped(::ffff:)/ULA(fc00::/7)/link-local(fe80::/10) 及域名解析到内网未防，可接受
const isBlockedSsrfHost = (hostname: string): boolean => {
  const host = hostname.toLowerCase().replace(/^\[|\]$/g, '')
  if (host === 'localhost' || host === '::1' || host.endsWith('.local') || host.endsWith('.internal')) return true
  const m = host.match(/^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})$/)
  if (!m) return false
  const a = Number(m[1])
  const b = Number(m[2])
  if (a === 0 || a === 127 || a === 10) return true
  if (a === 172 && b >= 16 && b <= 31) return true
  if (a === 192 && b === 168) return true
  if (a === 169 && b === 254) return true
  return false
}

@Injectable()
export class NavService {
  constructor(
    @InjectRepository(Category)
    private readonly categoryRepository: Repository<Category>,
    @InjectRepository(Website)
    private readonly websiteRepository: Repository<Website>,
  ) {}

  // 分类相关方法
  async getCategories() {
    return await this.categoryRepository.find({
      order: { sort: 'ASC' },
    })
  }

  async getCategoriesPaging(paginationDto: PaginationDto) {
    return await this.categoryRepository.findAndCount({
      order: { sort: 'ASC', createTime: 1 },
      skip: paginationDto.skip,
      take: paginationDto.take,
    })
  }

  async getCategoryById(id: number) {
    const category = await this.categoryRepository.findOne({
      where: { id },
    })
    if (!category) {
      throw new NotFoundException(`分类ID ${id} 不存在`)
    }
    return category
  }

  async createCategory(dto: dtoMod.CreateCategoryDto) {
    const category = this.categoryRepository.create({
      ...dto,
      sort: dto.sort || 0,
      createTime: new Date(),
      updateTime: new Date(),
    })
    return await this.categoryRepository.save(category)
  }

  async updateCategory(id: number, dto: dtoMod.UpdateCategoryDto) {
    const category = await this.getCategoryById(id)
    Object.assign(category, dto)
    category.updateTime = new Date()
    return await this.categoryRepository.save(category)
  }

  async deleteCategory(id: number) {
    await this.getCategoryById(id)

    // 删除该分类下的所有网站
    await this.websiteRepository.delete({ categoryId: id })

    // 删除分类
    const result = await this.categoryRepository.delete(id)
    if (result.affected === 0) {
      throw new NotFoundException(`分类ID ${id} 不存在`)
    }

    return { success: true }
  }

  // 批量删除分类及其网站
  async deleteCategoryByIds(ids: number[]) {
    // 删除这些分类下的所有网站
    await this.websiteRepository.delete({ categoryId: In(ids) })

    // 删除分类
    await this.categoryRepository.delete(ids)
    return { success: true }
  }

  // 网站相关方法
  async getWebsites() {
    return await this.websiteRepository.find({
      order: { sort: 'ASC' },
    })
  }

  async getWebsiteById(id: number) {
    const website = await this.websiteRepository.findOne({
      where: { id },
    })
    if (!website) {
      throw new NotFoundException(`网站ID ${id} 不存在`)
    }
    return website
  }

  async getWebsitesByCategory(categoryId: number) {
    return await this.websiteRepository.find({
      where: { categoryId },
      order: { sort: 'ASC' },
    })
  }
  async getWebsitesByCategoryPaging(categoryId: number, paginationDto: PaginationDto) {
    return await this.websiteRepository.findAndCount({
      where: { categoryId },
      order: { sort: 'ASC', createTime: 1 },
      skip: paginationDto.skip,
      take: paginationDto.take,
    })
  }

  async createWebsite(dto: dtoMod.CreateWebsiteDto) {
    // 验证分类是否存在
    await this.getCategoryById(dto.categoryId)

    const website = this.websiteRepository.create({
      ...dto,
      sort: dto.sort || 0,
      createTime: new Date(),
      updateTime: new Date(),
    })
    return await this.websiteRepository.save(website)
  }

  async updateWebsite(id: number, dto: dtoMod.UpdateWebsiteDto) {
    const website = await this.getWebsiteById(id)

    if (dto.categoryId) {
      // 验证新分类是否存在
      await this.getCategoryById(dto.categoryId)
    }

    Object.assign(website, dto)
    website.updateTime = new Date()
    return await this.websiteRepository.save(website)
  }

  async deleteWebsiteById(id: number) {
    await this.getWebsiteById(id) // 确保网站存在
    await this.websiteRepository.delete(id)
    return { success: true }
  }

  // 批量删除网站
  async deleteWebsiteByIds(ids: number[]) {
    await this.websiteRepository.delete(ids)
    return { success: true }
  }

  // 更新排序
  async updateSort(type: 'category' | 'website', id: number, sort: number) {
    const repository = type === 'category' ? this.categoryRepository : this.websiteRepository
    await repository.update(id, { sort, updateTime: new Date() })
    return { success: true }
  }

  // 获取完整的导航数据结构
  async getFullNavData() {
    const [categories, websites] = await Promise.all([this.getCategories(), this.getWebsites()])

    return categories
      .map((category) => ({
        id: category.id,
        name: category.name,
        sort: category.sort,
        items: websites
          .filter((website) => website.categoryId === category.id)
          .map((website) => ({
            id: website.id,
            name: website.name,
            description: website.description,
            url: website.url,
            color: website.color,
            sort: website.sort,
          }))
          .sort((a, b) => a.sort - b.sort),
      }))
      .sort((a, b) => a.sort - b.sort)
  }

  // 检查URL是否有效（用户输入，系统边界：拦截 SSRF + 设超时 + 不跟随重定向防绕过）
  async checkUrl(url: string): Promise<boolean> {
    try {
      const target = new URL(url)
      if (isBlockedSsrfHost(target.hostname)) return false
      const response = await fetch(url, { method: 'HEAD', signal: AbortSignal.timeout(5000), redirect: 'manual' })
      return response.ok
    } catch (error) {
      return false
    }
  }

  // 获取网站图标
  async getFavicon(url: string): Promise<string> {
    try {
      const domain = new URL(url).hostname
      return `https://www.google.com/s2/favicons?domain=${domain}&sz=64`
    } catch (error) {
      return ''
    }
  }
}
