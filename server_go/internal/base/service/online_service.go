package service

import (
	"context"
	"encoding/json"
	"strconv"
	"strings"
	"time"

	"github.com/go-redis/redis/v8"

	"server_go/internal/base/dto"
	"server_go/internal/base/rediskey"
	"server_go/pkg/logger"
	"server_go/pkg/utils"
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

	// 同批 pipeline 里 GET 记录 + TTL 取会话剩余有效期，不另开一轮 Redis 往返
	pipe := s.Redis.Pipeline()
	cmds := make([]*redis.StringCmd, 0, len(onlineKeys))
	ttlCmds := make([]*redis.DurationCmd, 0, len(onlineKeys))
	for _, key := range onlineKeys {
		cmds = append(cmds, pipe.Get(ctx, key))
		ttlCmds = append(ttlCmds, pipe.TTL(ctx, key))
	}
	if _, err := pipe.Exec(ctx); err != nil && err != redis.Nil {
		return nil, err
	}

	var rows []dto.ResOnlineUser
	for i, cmd := range cmds {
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
		// TTL 负值两种：-1 无过期时间、-2 恰在 GET 与 TTL 之间过期；后者 GET 既已拿到值，按 0 表达"即将失效"
		// go-redis 把 -1/-2 原样塞进 time.Duration（即 -1ns/-2ns，不是秒），故先判负值再换算秒
		ttl, ttlErr := ttlCmds[i].Result()
		switch {
		case ttlErr != nil || ttl == time.Duration(-1):
			user.ExpireSec = -1
		case ttl == time.Duration(-2):
			user.ExpireSec = 0
		default:
			user.ExpireSec = int64(ttl / time.Second)
		}
		// 格式对齐同记录的 loginTime（UTC 裸串，前端按 UTC 解析后转业务时区）
		if user.ExpireSec >= 0 {
			user.ExpireTime = utils.NowUTC().Add(time.Duration(user.ExpireSec) * time.Second).Format("2006-01-02T15:04:05")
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
