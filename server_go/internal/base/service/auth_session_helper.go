package service

import (
	"context"
	"encoding/json"
	"strconv"

	"github.com/go-redis/redis/v8"

	"server_go/internal/base/rediskey"
	rds "server_go/pkg/redis"
)

func clearAdminOnlineSessions(ctx context.Context, userID int) error {
	if rds.Client == nil {
		return nil
	}

	if err := rds.Client.Del(ctx, rediskey.AdminOnline(userID)).Err(); err != nil {
		return err
	}

	var cursor uint64
	for {
		keys, next, err := rds.Client.Scan(ctx, cursor, rediskey.AdminOnlinePattern(userID), 50).Result()
		if err != nil {
			return err
		}
		if len(keys) != 0 {
			if err := rds.Client.Del(ctx, keys...).Err(); err != nil {
				return err
			}
		}
		cursor = next
		if cursor == 0 {
			return nil
		}
	}
}

func removeAdminOnlineByToken(ctx context.Context, userID int, token string) error {
	if rds.Client == nil || token == "" {
		return nil
	}

	legacyKey := rediskey.AdminOnline(userID)
	legacyVal, err := rds.Client.Get(ctx, legacyKey).Result()
	if err != nil && err != redis.Nil {
		return err
	}
	if legacyVal != "" {
		var legacyOnline map[string]interface{}
		if err := json.Unmarshal([]byte(legacyVal), &legacyOnline); err == nil {
			if legacyOnline["jwtToken"] == token {
				return rds.Client.Del(ctx, legacyKey).Err()
			}
		}
	}

	var cursor uint64
	for {
		keys, next, err := rds.Client.Scan(ctx, cursor, rediskey.AdminOnlinePattern(userID), 50).Result()
		if err != nil {
			return err
		}
		for _, key := range keys {
			val, err := rds.Client.Get(ctx, key).Result()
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
				return rds.Client.Del(ctx, key).Err()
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
