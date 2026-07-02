import { Body, Controller, Delete, Get, Param, Post, Put, Query, ParseArrayPipe, ParseIntPipe } from '@nestjs/common'
import { ApiBearerAuth, ApiTags, ApiOperation } from '@nestjs/swagger'

import * as decorators from 'src/common/decorators'
import { PaginationPipe } from 'src/common/pipes'
import { PaginationDto } from 'src/common/base_dto'
import { NavService } from './nav.service'
import * as dtoMod from './nav.dto'
import * as navDataType from './nav.types'

@ApiTags('导航管理')
@ApiBearerAuth()
@Controller('nav')
export class NavController {
  constructor(private readonly navService: NavService) {}

  @decorators.Public()
  @Get('data')
  @ApiOperation({ summary: '获取前端展示的导航数据' })
  @decorators.ApiDataResponse(decorators.typeEnum.objectArr, navDataType.NavDataItem)
  async getNavData() {
    const data = await this.navService.getFullNavData()
    return data
  }

  // @Get('categories')
  // @ApiOperation({ summary: '获取分类列表' })
  // @ApiDataResponse(typeEnum.objectArr, CategoryResponse)
  // async getCategories() {
  //   const categories = await this.navService.getCategoriesPaging()
  //   return DataObj.create({
  //     rows: categories[0],
  //     total: categories[1],
  //   })
  // }

  @Get('categories')
  @ApiOperation({ summary: '分页获取分类列表' })
  @decorators.ApiDataResponse(decorators.typeEnum.objectArr, navDataType.CategoryResponse)
  async getCategoriesPaging(@Query(PaginationPipe) paginationDto: PaginationDto) {
    const categories = await this.navService.getCategoriesPaging(paginationDto)
    return {
      rows: categories[0],
      total: categories[1],
    }
  }

  @Get('categories/:id')
  @ApiOperation({ summary: '获取分类详情' })
  @decorators.ApiDataResponse(decorators.typeEnum.object, navDataType.CategoryResponse)
  async getCategoryById(@Param('id', ParseIntPipe) id: number) {
    const category = await this.navService.getCategoryById(id)
    return category
  }

  @Post('categories')
  @decorators.RequiresPermissions('biz:nav:add')
  @ApiOperation({ summary: '创建分类' })
  @decorators.ApiDataResponse(decorators.typeEnum.object, navDataType.CategoryResponse)
  async createCategory(@Body() dto: dtoMod.CreateCategoryDto) {
    const result = await this.navService.createCategory(dto)
    return result
  }

  // @Put('categories/:id')
  // @ApiOperation({ summary: '更新分类' })
  // @ApiDataResponse(typeEnum.object, CategoryResponse)
  // async updateCategory(@Param('id', ParseIntPipe) id: number, @Body() dto: UpdateCategoryDto) {
  //   const result = await this.navService.updateCategory(id, dto)
  //   return DataObj.create(result)
  // }
  @Put('categories/:id')
  @decorators.RequiresPermissions('biz:nav:edit')
  @ApiOperation({ summary: '更新分类' })
  @decorators.ApiDataResponse(decorators.typeEnum.object, navDataType.CategoryResponse)
  async updateCategory(@Param('id', ParseIntPipe) id: number, @Body() dto: dtoMod.UpdateCategoryDto) {
    const result = await this.navService.updateCategory(id, dto)
    return result
  }

  @Delete('categories/:id')
  @decorators.RequiresPermissions('biz:nav:remove')
  @ApiOperation({ summary: '删除分类' })
  @decorators.ApiDataResponse(decorators.typeEnum.object, navDataType.BaseResponse)
  async deleteCategory(@Param('id', ParseIntPipe) id: number) {
    return await this.navService.deleteCategory(id)
  }

  @Delete('categories')
  @decorators.RequiresPermissions('biz:nav:remove')
  @ApiOperation({ summary: '批量删除分类' })
  @decorators.ApiDataResponse(decorators.typeEnum.object, navDataType.BaseResponse)
  async bulkDeleteCategories(
    @Body(new ParseArrayPipe({ items: Number, separator: ',' }))
    ids: number[],
  ) {
    return await this.navService.deleteCategoryByIds(ids)
  }

  @Get('websites')
  @ApiOperation({ summary: '获取网站列表' })
  @decorators.ApiDataResponse(decorators.typeEnum.objectArr, navDataType.WebsiteResponse)
  async getWebsites() {
    const websites = await this.navService.getWebsites()
    return websites
  }

  @Get('websites/:id')
  @ApiOperation({ summary: '获取网站详情' })
  @decorators.ApiDataResponse(decorators.typeEnum.object, navDataType.WebsiteResponse)
  async getWebsiteById(@Param('id', ParseIntPipe) id: number) {
    const website = await this.navService.getWebsiteById(id)
    return website
  }

  @Get('categories/:categoryId/websites')
  @ApiOperation({ summary: '获取分类下的网站列表' })
  @decorators.ApiDataResponse(decorators.typeEnum.objectArr, navDataType.WebsiteResponse)
  async getWebsitesByCategory(@Param('categoryId', ParseIntPipe) categoryId: number) {
    const websites = await this.navService.getWebsitesByCategory(categoryId)
    return websites
  }

  @Get('categories/:categoryId/websites/paging')
  @ApiOperation({ summary: '分页获取分类下的网站列表' })
  @decorators.ApiDataResponse(decorators.typeEnum.objectArr, navDataType.WebsiteResponse)
  async getWebsitesByCategoryPaging(
    @Param('categoryId', ParseIntPipe) categoryId: number,
    @Query(PaginationPipe) paginationDto: PaginationDto,
  ) {
    const websites = await this.navService.getWebsitesByCategoryPaging(categoryId, paginationDto)
    return {
      rows: websites[0],
      total: websites[1],
    }
  }

  @Post('websites')
  @decorators.RequiresPermissions('biz:nav:add')
  @ApiOperation({ summary: '创建网站' })
  @decorators.ApiDataResponse(decorators.typeEnum.object, navDataType.WebsiteResponse)
  async createWebsite(@Body() dto: dtoMod.CreateWebsiteDto) {
    const result = await this.navService.createWebsite(dto)
    return result
  }

  @Put('websites/:id')
  @decorators.RequiresPermissions('biz:nav:edit')
  @ApiOperation({ summary: '更新网站' })
  @decorators.ApiDataResponse(decorators.typeEnum.object, navDataType.WebsiteResponse)
  async updateWebsite(@Param('id', ParseIntPipe) id: number, @Body() dto: dtoMod.UpdateWebsiteDto) {
    const result = await this.navService.updateWebsite(id, dto)
    return result
  }

  @Delete('websites/:id')
  @decorators.RequiresPermissions('biz:nav:remove')
  @ApiOperation({ summary: '删除网站' })
  @decorators.ApiDataResponse(decorators.typeEnum.object, navDataType.BaseResponse)
  async deleteWebsite(@Param('id', ParseIntPipe) id: number) {
    return await this.navService.deleteWebsiteById(id)
  }

  // @Delete('websites')
  // @ApiOperation({ summary: '批量删除网站' })
  // @ApiDataResponse(typeEnum.object, BaseResponse)
  // async bulkDeleteWebsites(
  //   @Query('ids', new ParseArrayPipe({ items: Number, separator: ',' }))
  //   ids: number[],
  // ) {
  //   return await this.navService.deleteWebsiteByIds(ids)
  // }

  @Delete('websites')
  @decorators.RequiresPermissions('biz:nav:remove')
  @ApiOperation({ summary: '批量删除网站' })
  @decorators.ApiDataResponse(decorators.typeEnum.object, navDataType.BaseResponse)
  async bulkDeleteWebsites(
    @Body(new ParseArrayPipe({ items: Number, separator: ',' }))
    ids: number[],
  ) {
    return await this.navService.deleteWebsiteByIds(ids)
  }

  @Put(':type/:id/sort')
  @decorators.RequiresPermissions('biz:nav:edit')
  @ApiOperation({ summary: '更新排序' })
  @decorators.ApiDataResponse(decorators.typeEnum.object, navDataType.BaseResponse)
  async updateSort(
    @Param('type') type: 'categories' | 'websites',
    @Param('id', ParseIntPipe) id: number,
    @Body('sort', ParseIntPipe) sort: number,
  ) {
    return await this.navService.updateSort(type === 'categories' ? 'category' : 'website', id, sort)
  }

  @Get('check-url')
  @ApiOperation({ summary: '检查URL是否有效' })
  @decorators.ApiDataResponse(decorators.typeEnum.object, navDataType.BaseResponse)
  async checkUrl(@Query('url') url: string) {
    const result = await this.navService.checkUrl(url)
    return { success: result }
  }

  @Get('favicon')
  @ApiOperation({ summary: '获取网站图标' })
  @decorators.ApiDataResponse(decorators.typeEnum.string)
  async getFavicon(@Query('url') url: string) {
    const result = await this.navService.getFavicon(url)
    return result
  }
}
