import { Injectable, NotFoundException } from '@nestjs/common'
import { InjectRepository } from '@nestjs/typeorm'
import { DataSource, FindOptionsWhere, In, Like, Repository } from 'typeorm'

import { ssrfSafeProbe } from 'src/common/ssrf_guard'
import { Category, Website } from './nav.entities'
import * as dtoMod from './nav.dto'

@Injectable()
export class NavService {
  constructor(
    @InjectRepository(Category)
    private readonly categoryRepository: Repository<Category>,
    @InjectRepository(Website)
    private readonly websiteRepository: Repository<Website>,
    private readonly dataSource: DataSource,
  ) {}

  // 分类相关方法
  async getCategories() {
    return await this.categoryRepository.find({
      order: { sort: 'ASC' },
    })
  }

  async getCategoriesPaging(query: dtoMod.CategoryListDto) {
    const where: FindOptionsWhere<Category> = {}
    const name = query.name?.trim()
    const remark = query.remark?.trim()
    if (name) where.name = Like(`%${name}%`)
    if (remark) where.remark = Like(`%${remark}%`)
    return await this.categoryRepository.findAndCount({
      where,
      order: { sort: 'ASC', createTime: 1 },
      skip: query.skip,
      take: query.take,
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

  private async lockCategories(repo: Repository<Category>, ids: number[], requiredId?: number) {
    const categories = await repo.createQueryBuilder('category')
      .select('category.id')
      .where({ id: In(ids) })
      .orderBy('category.id', 'ASC')
      .setLock('pessimistic_write')
      .getMany()
    if (requiredId !== undefined && categories.length === 0) {
      throw new NotFoundException(`分类ID ${requiredId} 不存在`)
    }
  }

  private async deleteCategoriesInTransaction(ids: number[], singleId?: number) {
    const normalizedIds = Array.from(new Set(ids.filter((id) => Number.isInteger(id))))
    if (normalizedIds.length === 0) {
      return { success: true }
    }
    await this.dataSource.transaction(async (manager) => {
      const txCategoryRepo = manager.getRepository(Category)
      const txWebsiteRepo = manager.getRepository(Website)
      await this.lockCategories(txCategoryRepo, normalizedIds, singleId)
      // 先删这些分类下的所有网站，再删分类；两步共用同一事务仓储，任一步失败整体回滚
      await txWebsiteRepo.delete({ categoryId: In(normalizedIds) })
      const result = await txCategoryRepo.delete({ id: In(normalizedIds) })
      if (singleId !== undefined && result.affected === 0) {
        throw new NotFoundException(`分类ID ${singleId} 不存在`)
      }
    })
    return { success: true }
  }

  async deleteCategory(id: number) {
    return await this.deleteCategoriesInTransaction([id], id)
  }

  // 批量删除分类及其网站
  async deleteCategoryByIds(ids: number[]) {
    return await this.deleteCategoriesInTransaction(ids)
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
  async getWebsitesByCategoryPaging(categoryId: number, query: dtoMod.WebsiteListDto) {
    const where: FindOptionsWhere<Website> = { categoryId }
    const name = query.name?.trim()
    const url = query.url?.trim()
    if (name) where.name = Like(`%${name}%`)
    if (url) where.url = Like(`%${url}%`)
    return await this.websiteRepository.findAndCount({
      where,
      order: { sort: 'ASC', createTime: 1 },
      skip: query.skip,
      take: query.take,
    })
  }

  async createWebsite(dto: dtoMod.CreateWebsiteDto) {
    return this.dataSource.transaction(async (manager) => {
      await this.lockCategories(manager.getRepository(Category), [dto.categoryId], dto.categoryId)
      const repo = manager.getRepository(Website)
      const now = new Date()
      return repo.save(repo.create({ ...dto, sort: dto.sort ?? 0, createTime: now, updateTime: now }))
    })
  }

  async updateWebsite(id: number, dto: dtoMod.UpdateWebsiteDto) {
    return this.dataSource.transaction(async (manager) => {
      if (dto.categoryId !== undefined) {
        await this.lockCategories(manager.getRepository(Category), [dto.categoryId], dto.categoryId)
      }
      const repo = manager.getRepository(Website)
      const website = await repo.findOne({ where: { id }, lock: { mode: 'pessimistic_write' } })
      if (!website) throw new NotFoundException(`网站ID ${id} 不存在`)
      return repo.save(Object.assign(website, dto, { id, updateTime: new Date() }))
    })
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
  //
  // [人工决策-2026-08-05 10:52:31] SSRF 判据从本文件内联的字面量黑名单换成 src/common/ssrf_guard，推翻
  // [人工决策-2026-06-15 11:57:21]「仅字面量黑名单、接受残留」——ssx 拍板补齐残留：
  // IPv6 mapped(::ffff:)/ULA(fc00::/7)/link-local(fe80::/10)/CGNAT(100.64/10) 及域名解析到内网。
  // 收口理由：SSRF 判据属「单一实现收口」范畴，各处内联手写必然分叉（本项目 llysc/pi 三仓同源，
  // 曾各写一份且残留面互不相同）。
  //
  // [人工决策-2026-08-05 12:18:44] 探测改走 ssrfSafeProbe，不再用「validateFetchUrl 预校验 + fetch」：
  // 那个组合留着 DNS rebinding 窗口——预校验解析一次放行，fetch 建连时底层重新解析，攻击者的 DNS 在两次之间
  // rebind 到内网即可绕过（上一版注释里「域名解析到内网现已全防」的说法不成立，据此更正）。
  // ssrfSafeProbe 内部同时做预校验与「连接期校验 + pin 到已验证 IP」，把两次解析合成一次，并恒不跟随重定向
  async checkUrl(url: string): Promise<boolean> {
    try {
      const { ok } = await ssrfSafeProbe(url, 5000)
      return ok
    } catch (error) {
      // 校验不通过 / 探测失败均视为无效，是本方法的正常返回路径，不是吞错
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
