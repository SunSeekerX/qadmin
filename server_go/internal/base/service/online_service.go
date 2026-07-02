package service

import (
	"context"
	"encoding/json"
	"strconv"
	"strings"

	"github.com/go-redis/redis/v8"

	"server_go/internal/base/dto"
	"server_go/internal/base/rediskey"
	"server_go/pkg/logger"
)

var onlineLog = logger.Named("OnlineService")

// OnlineService 在线用户服务
type OnlineService struct {
	Redis *redis.Client
}

func NewOnlineService(rds *redis.Client) *OnlineService {
	return &OnlineService{Redis: rds}
}

// ListOnline 查询在线用户
func (s *OnlineService) ListOnline(ipaddr, userName string) (*dto.OnlineListResult, error) {
	ctx := context.Background()

	onlineKeys, err := s.scanKeys(ctx, rediskey.AdminOnlineAllPattern)
	if err != nil {
		return nil, err
	}
	if len(onlineKeys) == 0 {
		return &dto.OnlineListResult{Rows: []dto.ResOnlineUser{}, Total: 0}, nil
	}

	pipe := s.Redis.Pipeline()
	cmds := make([]*redis.StringCmd, 0, len(onlineKeys))
	for _, key := range onlineKeys {
		cmds = append(cmds, pipe.Get(ctx, key))
	}
	if _, err := pipe.Exec(ctx); err != nil && err != redis.Nil {
		return nil, err
	}

	var rows []dto.ResOnlineUser
	for _, cmd := range cmds {
		val, err := cmd.Result()
		if err != nil {
			if err != redis.Nil {
				continue
			}
			continue
		}
		// 反序列化到响应投影：jwtToken/sessionId 不在结构内，自然被丢弃
		var user dto.ResOnlineUser
		if err := json.Unmarshal([]byte(val), &user); err != nil {
			continue
		}
		// 过滤
		if ipaddr != "" && !strings.Contains(user.IPAddr, ipaddr) {
			continue
		}
		if userName != "" && !strings.Contains(user.UserName, userName) {
			continue
		}
		rows = append(rows, user)
	}

	if rows == nil {
		rows = []dto.ResOnlineUser{}
	}
	return &dto.OnlineListResult{Rows: rows, Total: len(rows)}, nil
}

// ForceLogout 强退用户
func (s *OnlineService) ForceLogout(tokenKey string) error {
	ctx := context.Background()

	if strings.HasPrefix(tokenKey, rediskey.AdminOnlinePrefix) {
		parts := strings.Split(tokenKey, ":")
		if len(parts) < 5 {
			return nil
		}
		uid, err := strconv.Atoi(parts[len(parts)-2])
		if err != nil {
			onlineLog.Warnw("ForceLogout 解析 userId 失败", "tokenKey", tokenKey, "error", err)
			return nil
		}
		val, err := s.Redis.Get(ctx, tokenKey).Result()
		if err != nil && err != redis.Nil {
			return err
		}
		if val != "" {
			var online map[string]interface{}
			if err := json.Unmarshal([]byte(val), &online); err != nil {
				return err
			}
			if jwtToken, ok := online["jwtToken"].(string); ok && jwtToken != "" {
				if err := s.Redis.SRem(ctx, rediskey.AdminTokens(uid), jwtToken).Err(); err != nil {
					return err
				}
				storedToken, err := s.Redis.Get(ctx, rediskey.AdminToken(uid)).Result()
				if err != nil && err != redis.Nil {
					return err
				}
				if storedToken == jwtToken {
					if err := s.Redis.Del(ctx, rediskey.AdminToken(uid)).Err(); err != nil {
						return err
					}
				}
			}
		}
		return s.Redis.Del(ctx, tokenKey).Err()
	}

	userIDStr := tokenKey
	if strings.Contains(tokenKey, ":") {
		parts := strings.Split(tokenKey, ":")
		userIDStr = parts[len(parts)-1]
	}
	uid, err := strconv.Atoi(userIDStr)
	if err != nil {
		onlineLog.Warnw("ForceLogout 解析 userId 失败", "tokenKey", tokenKey, "error", err)
		return nil
	}

	if err := s.Redis.Del(ctx, rediskey.AdminToken(uid)).Err(); err != nil {
		return err
	}
	if err := s.Redis.Del(ctx, rediskey.AdminTokens(uid)).Err(); err != nil {
		return err
	}
	return clearAdminOnlineSessions(ctx, uid)
}

// scanKeys 使用 SCAN 遍历匹配的 key（不用 KEYS 命令）
func (s *OnlineService) scanKeys(ctx context.Context, pattern string) ([]string, error) {
	var keys []string
	var cursor uint64
	for {
		batch, next, err := s.Redis.Scan(ctx, cursor, pattern, 200).Result()
		if err != nil {
			onlineLog.Warnw("SCAN 失败", "pattern", pattern, "error", err)
			return nil, err
		}
		keys = append(keys, batch...)
		cursor = next
		if cursor == 0 {
			break
		}
	}
	return keys, nil
}
