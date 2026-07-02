import { defineContract } from '@/lib/types'
import { validationError } from '@/lib/schemas'

// nav 模块白盒边界：按 DTO 精确约束打边界
// CreateCategoryDto: name @Length(2,50) @IsNotEmpty; sort @IsNumber @IsOptional
// CreateWebsiteDto: name @Length(2,100) @IsNotEmpty; url @IsUrl @IsNotEmpty; color @Length(7,7) @Matches(/^#[0-9A-Fa-f]{6}$/)
//                   categoryId @IsNumber @IsNotEmpty; description @Length(2,200) @IsOptional
export default defineContract({
  module: 'boundary.nav',
  endpoints: [
    // ===== 分类名称长度边界(白盒: @Length(2,50)) =====
    {
      id: 'category_name_1char',
      method: 'POST',
      path: '/nav/categories',
      description: '分类名1字符(minLen-1)应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { name: 'x' } },
      response: { status: 400, schema: validationError() },
    },
    {
      id: 'category_name_51chars',
      method: 'POST',
      path: '/nav/categories',
      description: '分类名51字符(maxLen+1)应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { name: 'a'.repeat(51) } },
      response: { status: 400, schema: validationError() },
    },
    {
      id: 'category_name_empty',
      method: 'POST',
      path: '/nav/categories',
      description: '分类名空字符串应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { name: '' } },
      response: { status: 400, schema: validationError() },
    },

    // ===== 网站 URL 校验(白盒: @IsUrl) =====
    {
      id: 'website_url_no_protocol',
      method: 'POST',
      path: '/nav/websites',
      description: '网站 URL 无协议(example.com)应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { name: 'QA站点', url: 'example.com', categoryId: 1 } },
      response: { status: 400, schema: validationError() },
    },
    {
      id: 'website_url_javascript',
      method: 'POST',
      path: '/nav/websites',
      description: '网站 URL javascript: 协议应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { name: 'QA站点', url: 'javascript:alert(1)', categoryId: 1 } },
      response: { status: 400, schema: validationError() },
    },
    {
      id: 'website_url_empty',
      method: 'POST',
      path: '/nav/websites',
      description: '网站 URL 空字符串应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { name: 'QA站点', url: '', categoryId: 1 } },
      response: { status: 400, schema: validationError() },
    },

    // ===== 颜色代码(白盒: @Length(7,7) @Matches(/^#[0-9A-Fa-f]{6}$/)) =====
    {
      id: 'website_color_6chars',
      method: 'POST',
      path: '/nav/websites',
      description: '颜色代码6字符(少#号)应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { name: 'QA站点', url: 'https://example.com', categoryId: 1, color: 'FF0000' } },
      response: { status: 400, schema: validationError() },
    },
    {
      id: 'website_color_8chars',
      method: 'POST',
      path: '/nav/websites',
      description: '颜色代码8字符(多1位)应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { name: 'QA站点', url: 'https://example.com', categoryId: 1, color: '#FF00001' } },
      response: { status: 400, schema: validationError() },
    },
    {
      id: 'website_color_invalid_hex',
      method: 'POST',
      path: '/nav/websites',
      description: '颜色代码含非法 hex 字符应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { name: 'QA站点', url: 'https://example.com', categoryId: 1, color: '#GGGGGG' } },
      response: { status: 400, schema: validationError() },
    },

    // ===== 网站名称长度边界(白盒: @Length(2,100)) =====
    {
      id: 'website_name_1char',
      method: 'POST',
      path: '/nav/websites',
      description: '网站名1字符(minLen-1)应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { name: 'x', url: 'https://example.com', categoryId: 1 } },
      response: { status: 400, schema: validationError() },
    },
    {
      id: 'website_name_101chars',
      method: 'POST',
      path: '/nav/websites',
      description: '网站名101字符(maxLen+1)应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { name: 'a'.repeat(101), url: 'https://example.com', categoryId: 1 } },
      response: { status: 400, schema: validationError() },
    },

    // ===== 描述长度边界(白盒: @Length(2,200)) =====
    {
      id: 'website_desc_1char',
      method: 'POST',
      path: '/nav/websites',
      description: '网站描述1字符(minLen-1)应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { name: 'QA站点', url: 'https://example.com', categoryId: 1, description: 'x' } },
      response: { status: 400, schema: validationError() },
    },
    {
      id: 'website_desc_201chars',
      method: 'POST',
      path: '/nav/websites',
      description: '网站描述201字符(maxLen+1)应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { name: 'QA站点', url: 'https://example.com', categoryId: 1, description: 'a'.repeat(201) } },
      response: { status: 400, schema: validationError() },
    },

    // ===== categoryId 类型混淆(白盒: @IsNumber @IsNotEmpty) =====
    {
      id: 'website_categoryid_string',
      method: 'POST',
      path: '/nav/websites',
      description: '网站 categoryId 传字符串应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { name: 'QA站点', url: 'https://example.com', categoryId: 'abc' } },
      response: { status: 400, schema: validationError() },
    },
    {
      id: 'website_missing_categoryid',
      method: 'POST',
      path: '/nav/websites',
      description: '网站缺 categoryId 应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { name: 'QA站点', url: 'https://example.com' } },
      response: { status: 400, schema: validationError() },
    },

    // ===== sort 类型混淆(白盒: @IsNumber @IsOptional) =====
    {
      id: 'category_sort_string',
      method: 'POST',
      path: '/nav/categories',
      description: '分类 sort 传字符串应校验失败',
      auth: 'admin',
      expect: 'validation',
      request: { body: { name: 'QA分类xx', sort: 'abc' } },
      response: { status: 400, schema: validationError() },
    },
  ],
})
