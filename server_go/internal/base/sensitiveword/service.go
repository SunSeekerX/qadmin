package sensitiveword

import (
	"errors"
	"sync"
	"time"

	"gorm.io/gorm"

	"server_go/internal/base/sensitiveword/model"
	"server_go/pkg/types"
)

// ========== 纯函数：DFA trie 构建与匹配（对齐 NestJS buildTrie/matchAll/replaceAll）==========

type trieNode struct {
	children map[rune]*trieNode
	end      bool
}

func buildTrie(words []string) *trieNode {
	root := &trieNode{children: map[rune]*trieNode{}}
	for _, word := range words {
		if word == "" {
			continue
		}
		node := root
		for _, ch := range word {
			if node.children[ch] == nil {
				node.children[ch] = &trieNode{children: map[rune]*trieNode{}}
			}
			node = node.children[ch]
		}
		node.end = true
	}
	return root
}

// matchAll 返回文本命中的敏感词（去重）
func matchAll(root *trieNode, text string) []string {
	runes := []rune(text)
	seen := map[string]bool{}
	var out []string
	for i := 0; i < len(runes); i++ {
		node := root
		for j := i; j < len(runes); j++ {
			next := node.children[runes[j]]
			if next == nil {
				break
			}
			node = next
			if node.end {
				w := string(runes[i : j+1])
				if !seen[w] {
					seen[w] = true
					out = append(out, w)
				}
			}
		}
	}
	if out == nil {
		out = []string{}
	}
	return out
}

// replaceAll 将命中的敏感词替换为掩码字符
func replaceAll(root *trieNode, text string, mask rune) string {
	runes := []rune(text)
	for i := 0; i < len(runes); i++ {
		node := root
		lastEnd := -1
		for j := i; j < len(runes); j++ {
			next := node.children[runes[j]]
			if next == nil {
				break
			}
			node = next
			if node.end {
				lastEnd = j + 1
			}
		}
		for k := i; k < lastEnd; k++ {
			runes[k] = mask
		}
	}
	return string(runes)
}

// ========== Service ==========

// SensitiveWordService 敏感词服务，对齐 NestJS SensitiveWordService
// L1 进程内 DFA，启用词低频变更，本实例写后即重建（多实例靠各自写或重启自愈）
type SensitiveWordService struct {
	DB   *gorm.DB
	mu   sync.RWMutex
	trie *trieNode
}

func NewSensitiveWordService(db *gorm.DB) *SensitiveWordService {
	s := &SensitiveWordService{DB: db, trie: buildTrie(nil)}
	_ = s.Reload()
	return s
}

// Reload 从 DB 重建内存 DFA
func (s *SensitiveWordService) Reload() error {
	var rows []model.SensitiveWord
	if err := s.DB.Select("word").Where("status = '0'").Find(&rows).Error; err != nil {
		return err
	}
	words := make([]string, 0, len(rows))
	for _, r := range rows {
		words = append(words, r.Word)
	}
	t := buildTrie(words)
	s.mu.Lock()
	s.trie = t
	s.mu.Unlock()
	return nil
}

// Validate 返回文本命中的敏感词列表
func (s *SensitiveWordService) Validate(text string) []string {
	if text == "" {
		return []string{}
	}
	s.mu.RLock()
	t := s.trie
	s.mu.RUnlock()
	return matchAll(t, text)
}

// Replace 将敏感词替换为掩码
func (s *SensitiveWordService) Replace(text string, mask rune) string {
	if text == "" {
		return text
	}
	s.mu.RLock()
	t := s.trie
	s.mu.RUnlock()
	return replaceAll(t, text, mask)
}

func (s *SensitiveWordService) List(word, status string, skip, take int) ([]model.SensitiveWord, int64, error) {
	var rows []model.SensitiveWord
	var total int64
	q := s.DB.Model(&model.SensitiveWord{})
	if word != "" {
		q = q.Where("word LIKE ?", "%"+word+"%")
	}
	if status != "" {
		q = q.Where("status = ?", status)
	}
	if err := q.Count(&total).Error; err != nil {
		return nil, 0, err
	}
	err := q.Order("create_time ASC").Offset(skip).Limit(take).Find(&rows).Error
	return rows, total, err
}

func (s *SensitiveWordService) FindByID(id int) (*model.SensitiveWord, error) {
	var w model.SensitiveWord
	if err := s.DB.Where("id = ?", id).First(&w).Error; err != nil {
		if errors.Is(err, gorm.ErrRecordNotFound) {
			return nil, nil
		}
		return nil, err
	}
	return &w, nil
}

func (s *SensitiveWordService) Add(word, status, operator string) error {
	now := time.Now().UTC()
	w := model.SensitiveWord{Word: word, Status: defaultStr(status, "0")}
	w.CreateBy, w.UpdateBy = operator, operator
	w.CreateTime = types.FlexTime{Time: now}
	w.UpdateTime = types.FlexTime{Time: now}
	if err := s.DB.Create(&w).Error; err != nil {
		return err
	}
	return s.Reload()
}

func (s *SensitiveWordService) Update(id int, word, status, operator string) error {
	exist, err := s.FindByID(id)
	if err != nil {
		return err
	}
	if exist == nil {
		return errors.New("敏感词不存在")
	}
	if err := s.DB.Model(&model.SensitiveWord{}).Where("id = ?", id).Updates(map[string]any{
		"word": word, "status": status, "update_by": operator, "update_time": time.Now().UTC(),
	}).Error; err != nil {
		return err
	}
	return s.Reload()
}

func (s *SensitiveWordService) Delete(ids []int) error {
	if err := s.DB.Where("id IN ?", ids).Delete(&model.SensitiveWord{}).Error; err != nil {
		return err
	}
	return s.Reload()
}

func defaultStr(v, def string) string {
	if v == "" {
		return def
	}
	return v
}
