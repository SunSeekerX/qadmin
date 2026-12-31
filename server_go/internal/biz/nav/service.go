package nav

import (
	"errors"
	"net/http"
	"net/url"
	"regexp"
	"sort"
	"strconv"
	"strings"
	"time"

	"gorm.io/gorm"
	"gorm.io/gorm/clause"

	"server_go/internal/biz/nav/model"
	"server_go/pkg/types"
)

// NavService 导航管理服务，对齐 NestJS NavService
// biz_nav_category / biz_nav_website 全局共享，无租户过滤
type NavService struct{ DB *gorm.DB }

func NewNavService(db *gorm.DB) *NavService { return &NavService{DB: db} }

var ErrNotFound = errors.New("not found")

// ========== 分类 ==========

func (s *NavService) GetCategories() ([]model.BizNavCategory, error) {
	var list []model.BizNavCategory
	err := s.DB.Order("sort ASC").Find(&list).Error
	return list, err
}

func (s *NavService) GetCategoriesPaging(skip, take int) ([]model.BizNavCategory, int64, error) {
	var list []model.BizNavCategory
	var total int64
	if err := s.DB.Model(&model.BizNavCategory{}).Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := s.DB.Order("sort ASC, create_time ASC").Offset(skip).Limit(take).Find(&list).Error
	return list, total, err
}

func (s *NavService) GetCategoryByID(id int) (*model.BizNavCategory, error) {
	var c model.BizNavCategory
	if err := s.DB.Where("id = ?", id).First(&c).Error; err != nil {
		if errors.Is(err, gorm.ErrRecordNotFound) {
			return nil, ErrNotFound
		}
		return nil, err
	}
	return &c, nil
}

func (s *NavService) CreateCategory(c *model.BizNavCategory, operator string) error {
	now := time.Now().UTC()
	c.CreateBy = operator
	c.UpdateBy = operator
	c.CreateTime = types.FlexTime{Time: now}
	c.UpdateTime = types.FlexTime{Time: now}
	return s.DB.Create(c).Error
}

func (s *NavService) UpdateCategory(id int, fields map[string]any, operator string) error {
	if _, err := s.GetCategoryByID(id); err != nil {
		return err
	}
	fields["update_by"] = operator
	fields["update_time"] = time.Now().UTC()
	return s.DB.Model(&model.BizNavCategory{}).Where("id = ?", id).Updates(fields).Error
}

func lockCategories(tx *gorm.DB, ids []int, required bool) error {
	var categories []model.BizNavCategory
	if err := tx.Clauses(clause.Locking{Strength: "UPDATE"}).Select("id").
		Where("id IN ?", ids).Order("id").Find(&categories).Error; err != nil {
		return err
	}
	if required && len(categories) == 0 {
		return ErrNotFound
	}
	return nil
}

func (s *NavService) DeleteCategory(id int) error {
	return s.deleteCategories([]int{id}, true)
}

// DeleteCategoryByIDs 批量删除分类及其网站
func (s *NavService) DeleteCategoryByIDs(ids []int) error {
	return s.deleteCategories(ids, false)
}

func (s *NavService) deleteCategories(ids []int, required bool) error {
	if len(ids) == 0 {
		return nil
	}
	return s.DB.Transaction(func(tx *gorm.DB) error {
		if err := lockCategories(tx, ids, required); err != nil {
			return err
		}
		if err := tx.Where("categoryId IN ?", ids).Delete(&model.BizNavWebsite{}).Error; err != nil {
			return err
		}
		return tx.Where("id IN ?", ids).Delete(&model.BizNavCategory{}).Error
	})
}

// ========== 网站 ==========

func (s *NavService) GetWebsites() ([]model.BizNavWebsite, error) {
	var list []model.BizNavWebsite
	err := s.DB.Order("sort ASC").Find(&list).Error
	return list, err
}

func (s *NavService) GetWebsiteByID(id int) (*model.BizNavWebsite, error) {
	var w model.BizNavWebsite
	if err := s.DB.Where("id = ?", id).First(&w).Error; err != nil {
		if errors.Is(err, gorm.ErrRecordNotFound) {
			return nil, ErrNotFound
		}
		return nil, err
	}
	return &w, nil
}

func (s *NavService) GetWebsitesByCategory(categoryID int) ([]model.BizNavWebsite, error) {
	var list []model.BizNavWebsite
	err := s.DB.Where("categoryId = ?", categoryID).Order("sort ASC").Find(&list).Error
	return list, err
}

func (s *NavService) GetWebsitesByCategoryPaging(categoryID, skip, take int) ([]model.BizNavWebsite, int64, error) {
	var list []model.BizNavWebsite
	var total int64
	q := s.DB.Model(&model.BizNavWebsite{}).Where("categoryId = ?", categoryID)
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := q.Order("sort ASC, create_time ASC").Offset(skip).Limit(take).Find(&list).Error
	return list, total, err
}

// CreateWebsite 创建网站（先校验分类存在，对齐 NestJS createWebsite）
func (s *NavService) CreateWebsite(w *model.BizNavWebsite, operator string) error {
	now := time.Now().UTC()
	w.CreateBy = operator
	w.UpdateBy = operator
	w.CreateTime = types.FlexTime{Time: now}
	w.UpdateTime = types.FlexTime{Time: now}
	return s.DB.Transaction(func(tx *gorm.DB) error {
		if err := lockCategories(tx, []int{w.CategoryID}, true); err != nil {
			return err
		}
		return tx.Create(w).Error
	})
}

// UpdateWebsite 更新网站（若改分类则校验新分类存在）
func (s *NavService) UpdateWebsite(id int, fields map[string]any, newCategoryID *int, operator string) error {
	return s.DB.Transaction(func(tx *gorm.DB) error {
		if newCategoryID != nil {
			if err := lockCategories(tx, []int{*newCategoryID}, true); err != nil {
				return err
			}
		}
		locked := tx.Clauses(clause.Locking{Strength: "UPDATE"})
		if _, err := NewNavService(locked).GetWebsiteByID(id); err != nil {
			return err
		}
		fields["update_by"] = operator
		fields["update_time"] = time.Now().UTC()
		return tx.Model(&model.BizNavWebsite{}).Where("id = ?", id).Updates(fields).Error
	})
}

func (s *NavService) DeleteWebsiteByID(id int) error {
	if _, err := s.GetWebsiteByID(id); err != nil {
		return err
	}
	return s.DB.Where("id = ?", id).Delete(&model.BizNavWebsite{}).Error
}

func (s *NavService) DeleteWebsiteByIDs(ids []int) error {
	if len(ids) == 0 {
		return nil
	}
	return s.DB.Where("id IN ?", ids).Delete(&model.BizNavWebsite{}).Error
}

// UpdateSort 更新排序（type: category|website）
func (s *NavService) UpdateSort(typ string, id, sort int) error {
	var m any
	if typ == "category" {
		m = &model.BizNavCategory{}
	} else {
		m = &model.BizNavWebsite{}
	}
	// 对齐 NestJS：排序更新同时刷新 update_time
	return s.DB.Model(m).Where("id = ?", id).Updates(map[string]any{"sort": sort, "update_time": time.Now().UTC()}).Error
}

// NavDataItem 前端展示用的导航数据结构（对齐 NestJS getFullNavData）
type NavDataWebsite struct {
	ID          int    `json:"id"`
	Name        string `json:"name"`
	Description string `json:"description"`
	URL         string `json:"url"`
	Color       string `json:"color"`
	Sort        int    `json:"sort"`
}

type NavDataItem struct {
	ID    int              `json:"id"`
	Name  string           `json:"name"`
	Sort  int              `json:"sort"`
	Items []NavDataWebsite `json:"items"`
}

// GetFullNavData 组装分类+网站的完整导航树（分类与网站均按 sort 升序）
func (s *NavService) GetFullNavData() ([]NavDataItem, error) {
	categories, err := s.GetCategories()
	if err != nil {
		return nil, err
	}
	websites, err := s.GetWebsites()
	if err != nil {
		return nil, err
	}
	result := make([]NavDataItem, 0, len(categories))
	for _, cat := range categories {
		items := make([]NavDataWebsite, 0)
		for _, w := range websites {
			if w.CategoryID == cat.ID {
				items = append(items, NavDataWebsite{
					ID: w.ID, Name: w.Name, Description: w.Description,
					URL: w.URL, Color: w.Color, Sort: w.Sort,
				})
			}
		}
		sort.Slice(items, func(i, j int) bool { return items[i].Sort < items[j].Sort })
		result = append(result, NavDataItem{ID: cat.ID, Name: cat.Name, Sort: cat.Sort, Items: items})
	}
	sort.Slice(result, func(i, j int) bool { return result[i].Sort < result[j].Sort })
	return result, nil
}

var ipv4Re = regexp.MustCompile(`^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})$`)

// isBlockedSsrfHost 拦截指向本机/内网/云元数据的 host，防 SSRF（按字面量判断，不做 DNS 解析）
// 对齐 NestJS isBlockedSsrfHost；[人工决策-2026-06-15 11:57:21] 仅字面量黑名单+超时的轻量防护
func isBlockedSsrfHost(hostname string) bool {
	host := strings.ToLower(strings.Trim(hostname, "[]"))
	if host == "localhost" || host == "::1" || strings.HasSuffix(host, ".local") || strings.HasSuffix(host, ".internal") {
		return true
	}
	m := ipv4Re.FindStringSubmatch(host)
	if m == nil {
		return false
	}
	a, _ := strconv.Atoi(m[1])
	b, _ := strconv.Atoi(m[2])
	if a == 0 || a == 127 || a == 10 {
		return true
	}
	if a == 172 && b >= 16 && b <= 31 {
		return true
	}
	if a == 192 && b == 168 {
		return true
	}
	if a == 169 && b == 254 {
		return true
	}
	return false
}

// CheckURL 检查 URL 是否有效（用户输入边界：拦截 SSRF + 5s 超时 + 不跟随重定向）
func (s *NavService) CheckURL(rawURL string) bool {
	target, err := url.Parse(rawURL)
	if err != nil || target.Host == "" {
		return false
	}
	if isBlockedSsrfHost(target.Hostname()) {
		return false
	}
	client := &http.Client{
		Timeout: 5 * time.Second,
		CheckRedirect: func(req *http.Request, via []*http.Request) error {
			return http.ErrUseLastResponse // 不跟随重定向防绕过
		},
	}
	req, err := http.NewRequest(http.MethodHead, rawURL, nil)
	if err != nil {
		return false
	}
	resp, err := client.Do(req)
	if err != nil {
		return false
	}
	defer resp.Body.Close()
	return resp.StatusCode >= 200 && resp.StatusCode < 300
}

// GetFavicon 返回 google favicon 服务地址（对齐 NestJS getFavicon）
func (s *NavService) GetFavicon(rawURL string) string {
	target, err := url.Parse(rawURL)
	if err != nil || target.Hostname() == "" {
		return ""
	}
	return "https://www.google.com/s2/favicons?domain=" + target.Hostname() + "&sz=64"
}
