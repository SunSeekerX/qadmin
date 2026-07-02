require 'uri'

# 导航服务：分类(category) + 网站(website) CRUD + 公开导航数据 + URL 校验/favicon
# 逐行对齐 NestJS NavService(nav.service.ts)。全局表无 tenant_id，分类与网站关联由程序拼
class NavService
  class << self
    # ========== 分类 ==========

    # 全部分类（按 sort 升序）
    def categories
      BizCategory.order(sort: :asc).map { |r| category_row(r) }
    end

    # 分页分类（ORDER BY sort ASC, create_time ASC）
    def categories_paging(offset: 0, limit: 0)
      q = BizCategory.order(sort: :asc, create_time: :asc)
      total = BizCategory.count
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| category_row(r) }, total]
    end

    def category_by_id(id)
      row = BizCategory.where(id: id).first
      raise ApiException.new("分类ID #{id} 不存在") if row.nil?

      category_row(row)
    end

    def create_category(dto, user_name)
      now = Time.now.utc
      row = BizCategory.new(
        name: dto['name'], sort: (dto['sort'] || 0).to_i, remark: dto['remark'].to_s,
        create_by: user_name, update_by: user_name, create_time: now, update_time: now
      )
      row.save!
      category_row(row)
    end

    def update_category(id, dto, user_name)
      category_by_id(id) # 确保存在
      attrs = { update_by: user_name, update_time: Time.now.utc }
      attrs[:name] = dto['name'] unless dto['name'].nil?
      attrs[:sort] = dto['sort'].to_i unless dto['sort'].nil?
      attrs[:remark] = dto['remark'] unless dto['remark'].nil?
      BizCategory.where(id: id).update_all(attrs)
    end

    # 删除单个分类 + 其下所有网站
    def delete_category(id)
      category_by_id(id)
      BizWebsite.where(categoryId: id).delete_all
      BizCategory.where(id: id).delete_all
      { 'success' => true }
    end

    # 批量删除分类 + 其下所有网站
    def delete_categories(ids)
      list = ids.map(&:to_i).select(&:positive?)
      unless list.empty?
        BizWebsite.where(categoryId: list).delete_all
        BizCategory.where(id: list).delete_all
      end
      { 'success' => true }
    end

    # ========== 网站 ==========

    def websites
      BizWebsite.order(sort: :asc).map { |r| website_row(r) }
    end

    def website_by_id(id)
      row = BizWebsite.where(id: id).first
      raise ApiException.new("网站ID #{id} 不存在") if row.nil?

      website_row(row)
    end

    def websites_by_category(category_id)
      BizWebsite.where(categoryId: category_id).order(sort: :asc).map { |r| website_row(r) }
    end

    def websites_by_category_paging(category_id, offset: 0, limit: 0)
      q = BizWebsite.where(categoryId: category_id).order(sort: :asc, create_time: :asc)
      total = BizWebsite.where(categoryId: category_id).count
      q = q.offset(offset).limit(limit) if limit.positive?
      [q.map { |r| website_row(r) }, total]
    end

    def create_website(dto, user_name)
      category_by_id(dto['categoryId'].to_i) # 验证分类存在
      now = Time.now.utc
      row = BizWebsite.new(
        name: dto['name'], description: dto['description'] || '', url: dto['url'],
        color: dto['color'], sort: (dto['sort'] || 0).to_i, categoryId: dto['categoryId'].to_i,
        remark: dto['remark'].to_s, create_by: user_name, update_by: user_name,
        create_time: now, update_time: now
      )
      row.save!
      website_row(row)
    end

    def update_website(id, dto, user_name)
      website_by_id(id) # 确保存在
      category_by_id(dto['categoryId'].to_i) unless dto['categoryId'].nil? # 验证新分类存在
      attrs = { update_by: user_name, update_time: Time.now.utc }
      attrs[:name] = dto['name'] unless dto['name'].nil?
      attrs[:description] = dto['description'] unless dto['description'].nil?
      attrs[:url] = dto['url'] unless dto['url'].nil?
      attrs[:color] = dto['color'] unless dto['color'].nil?
      attrs[:sort] = dto['sort'].to_i unless dto['sort'].nil?
      attrs[:categoryId] = dto['categoryId'].to_i unless dto['categoryId'].nil?
      attrs[:remark] = dto['remark'] unless dto['remark'].nil?
      BizWebsite.where(id: id).update_all(attrs)
    end

    def delete_website(id)
      website_by_id(id)
      BizWebsite.where(id: id).delete_all
      { 'success' => true }
    end

    def delete_websites(ids)
      list = ids.map(&:to_i).select(&:positive?)
      BizWebsite.where(id: list).delete_all unless list.empty?
      { 'success' => true }
    end

    # 更新排序（type: 'category' | 'website'）
    def update_sort(type, id, sort)
      now = Time.now.utc
      if type == 'category'
        BizCategory.where(id: id).update_all(sort: sort, update_time: now)
      else
        BizWebsite.where(id: id).update_all(sort: sort, update_time: now)
      end
      { 'success' => true }
    end

    # 完整导航数据结构（分类含其网站，均按 sort 升序）
    def full_nav_data
      cats = categories
      sites = websites
      cats.map do |c|
        {
          'id' => c['id'], 'name' => c['name'], 'sort' => c['sort'],
          'items' => sites.select { |w| w['categoryId'] == c['id'] }
                          .sort_by { |w| w['sort'] }
                          .map do |w|
                            {
                              'id' => w['id'], 'name' => w['name'], 'description' => w['description'],
                              'url' => w['url'], 'color' => w['color'], 'sort' => w['sort']
                            }
                          end
        }
      end.sort_by { |c| c['sort'] }
    end

    # 检查 URL 是否有效（系统边界：拦截 SSRF + 超时 + 不跟随重定向）。对齐 NestJS checkUrl
    def check_url(url)
      target = URI.parse(url)
      return false if blocked_ssrf_host?(target.host.to_s)

      res = HttpClient.request(url, method: :head, label: 'NavCheckUrl')
      res.code.to_i >= 200 && res.code.to_i < 400
    rescue StandardError => e
      warn e.full_message
      false
    end

    # 获取网站图标（Google favicon 服务）。对齐 NestJS getFavicon
    def favicon(url)
      domain = URI.parse(url).host
      domain ? "https://www.google.com/s2/favicons?domain=#{domain}&sz=64" : ''
    rescue StandardError => e
      warn e.full_message
      ''
    end

    private

    # 拦截指向本机/内网/云元数据的 host（字面量黑名单，不做 DNS 解析）。对齐 NestJS isBlockedSsrfHost
    def blocked_ssrf_host?(hostname)
      host = hostname.downcase.gsub(/\A\[|\]\z/, '')
      return true if host == 'localhost' || host == '::1' || host.end_with?('.local') || host.end_with?('.internal')

      m = host.match(/\A(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})\z/)
      return false if m.nil?

      a = m[1].to_i
      b = m[2].to_i
      return true if a == 0 || a == 127 || a == 10
      return true if a == 172 && b >= 16 && b <= 31
      return true if a == 192 && b == 168
      return true if a == 169 && b == 254

      false
    end

    def category_row(r)
      {
        'id' => r.id, 'name' => r.name, 'sort' => r.sort,
        'createTime' => r.create_time, 'updateTime' => r.update_time,
        'createBy' => r.create_by, 'updateBy' => r.update_by, 'remark' => r.remark
      }
    end

    def website_row(r)
      {
        'id' => r.id, 'name' => r.name, 'description' => r.description, 'url' => r.url,
        'color' => r.color, 'sort' => r.sort, 'categoryId' => r.categoryId,
        'createTime' => r.create_time, 'updateTime' => r.update_time,
        'createBy' => r.create_by, 'updateBy' => r.update_by, 'remark' => r.remark
      }
    end
  end
end
