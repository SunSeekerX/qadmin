package service

import (
	"context"
	"encoding/json"
	"strconv"

	"github.com/go-redis/redis/v8"

	"server_go/internal/base/rediskey"
	rds "server_go/pkg/redis"
)

// 凭据独立于在线展示记录，账号全退时两类键都必须清理。
func clearAdminSessions(ctx context.Context, client *redis.Client, userID int) error {
	if err := client.Del(ctx, rediskey.AdminToken(userID), rediskey.AdminTokens(userID), rediskey.AdminOnline(userID)).Err(); err != nil {
		return err
	}
	online := NewOnlineService(client)
	for _, pattern := range []string{rediskey.AdminSessionToken(userID, "*"), rediskey.AdminOnlinePattern(userID)} {
		keys, err := online.scanKeys(ctx, pattern)
		if err != nil {
			return err
		}
		if len(keys) > 0 {
			if err := client.Del(ctx, keys...).Err(); err != nil {
				return err
			}
		}
	}
	return nil
}

// 退出和单设备强退共用原子比较，旧请求不能删除异地新登录。
func revokeAdminSession(ctx context.Context, client *redis.Client, uid int, sid, token string) error {
	const script = `
redis.call('SREM', KEYS[1], ARGV[1])
if redis.call('GET', KEYS[2]) == ARGV[1] then redis.call('DEL', KEYS[2]) end
if KEYS[3] then
  if redis.call('GET', KEYS[3]) == ARGV[1] then redis.call('DEL', KEYS[3]) end
  redis.call('DEL', KEYS[4])
end
return 1`
	keys := []string{rediskey.AdminTokens(uid), rediskey.AdminToken(uid)}
	if sid != "" {
		keys = append(keys, rediskey.AdminSessionToken(uid, sid), rediskey.AdminOnlineSession(uid, sid))
	}
	if err := client.Eval(ctx, script, keys, token).Err(); err != nil {
		return err
	}
	if sid == "" {
		return removeAdminOnlineByToken(ctx, client, uid, token)
	}
	return nil
}

func removeAdminOnlineByToken(ctx context.Context, client *redis.Client, userID int, token string) error {
	legacyKey := rediskey.AdminOnline(userID)
	legacyVal, err := client.Get(ctx, legacyKey).Result()
	if err != nil && err != redis.Nil {
		return err
	}
	if legacyVal != "" {
		var legacyOnline map[string]interface{}
		if err := json.Unmarshal([]byte(legacyVal), &legacyOnline); err == nil {
			if legacyOnline["jwtToken"] == token {
				return client.Del(ctx, legacyKey).Err()
			}
		}
	}

	var cursor uint64
	for {
		keys, next, err := client.Scan(ctx, cursor, rediskey.AdminOnlinePattern(userID), 50).Result()
		if err != nil {
			return err
		}
		for _, key := range keys {
			val, err := client.Get(ctx, key).Result()
			if err != nil {
				if err == redis.Nil {
					continue
				}
				return err
			}
			if val == "" {
				continue
			}
			var online map[string]interface{}
			if err := json.Unmarshal([]byte(val), &online); err != nil {
				continue
			}
			if online["jwtToken"] == token {
				return client.Del(ctx, key).Err()
			}
		}
		cursor = next
		if cursor == 0 {
			return nil
		}
	}
}

func ensureAdminVersion(ctx context.Context, userID int) (int, error) {
	if rds.Client == nil {
		return 1, nil
	}

	result, err := rds.Client.Eval(
		ctx,
		"redis.call('SET', KEYS[1], ARGV[1], 'NX'); return redis.call('GET', KEYS[1])",
		[]string{rediskey.AdminVersion(userID)},
		"1",
	).Text()
	if err != nil {
		return 0, err
	}

	version, err := strconv.Atoi(result)
	if err != nil || version < 1 {
		if err := rds.Client.Set(ctx, rediskey.AdminVersion(userID), "1", 0).Err(); err != nil {
			return 0, err
		}
		return 1, nil
	}
	return version, nil
}

func bumpAdminVersionIfExists(ctx context.Context, userID int) error {
	if rds.Client == nil {
		return nil
	}

	exists, err := rds.Client.Exists(ctx, rediskey.AdminVersion(userID)).Result()
	if err != nil || exists == 0 {
		return err
	}
	if err := rds.Client.Incr(ctx, rediskey.AdminVersion(userID)).Err(); err != nil {
		return err
	}
	return nil
}
