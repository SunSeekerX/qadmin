// distributed_lock 分布式锁 — 对应 distributed_lock.service.ts
package rds

import (
	"context"
	"crypto/rand"
	"encoding/hex"
	"errors"
	"log"
	"time"

	"github.com/go-redis/redis/v8"
)

const defaultLockTTL = 30 * time.Second

var (
	ErrLockNotAcquired = errors.New("distributed lock: failed to acquire")

	luaLockRenew = redis.NewScript(`
if redis.call('GET', KEYS[1]) == ARGV[1] then
  redis.call('PEXPIRE', KEYS[1], tonumber(ARGV[2]))
  return 1
end
return 0
`)

	luaLockRelease = redis.NewScript(`
if redis.call('GET', KEYS[1]) == ARGV[1] then
  redis.call('DEL', KEYS[1])
  return 1
end
return 0
`)
)

func generateToken() (string, error) {
	b := make([]byte, 16)
	if _, err := rand.Read(b); err != nil {
		return "", err
	}
	return hex.EncodeToString(b), nil
}

func TryAcquire(ctx context.Context, rdb *redis.Client, key string, ttl time.Duration) (string, error) {
	if ttl <= 0 {
		ttl = defaultLockTTL
	}
	token, err := generateToken()
	if err != nil {
		return "", err
	}
	ok, err := rdb.SetNX(ctx, key, token, ttl).Result()
	if err != nil {
		return "", err
	}
	if !ok {
		return "", ErrLockNotAcquired
	}
	return token, nil
}

func Renew(ctx context.Context, rdb *redis.Client, key string, token string, ttl time.Duration) (bool, error) {
	result, err := luaLockRenew.Run(ctx, rdb, []string{key}, token, ttl.Milliseconds()).Int()
	if err != nil {
		return false, err
	}
	return result == 1, nil
}

func Release(ctx context.Context, rdb *redis.Client, key string, token string) (bool, error) {
	result, err := luaLockRelease.Run(ctx, rdb, []string{key}, token).Int()
	if err != nil {
		return false, err
	}
	return result == 1, nil
}

func WithLock(ctx context.Context, rdb *redis.Client, key string, ttl time.Duration, fn func(ctx context.Context) error) error {
	if ttl <= 0 {
		ttl = defaultLockTTL
	}

	token, err := TryAcquire(ctx, rdb, key, ttl)
	if err != nil {
		return err
	}

	renewInterval := ttl / 3
	if renewInterval < time.Second {
		renewInterval = time.Second
	}

	renewCtx, cancelRenew := context.WithCancel(ctx)
	defer cancelRenew()

	go func() {
		ticker := time.NewTicker(renewInterval)
		defer ticker.Stop()
		for {
			select {
			case <-renewCtx.Done():
				return
			case <-ticker.C:
				renewed, err := Renew(renewCtx, rdb, key, token, ttl)
				if err != nil {
					log.Printf("锁续租错误: %s: %v", key, err)
					return
				}
				if !renewed {
					log.Printf("锁续租失败: %s", key)
					return
				}
			}
		}
	}()

	fnErr := fn(ctx)

	cancelRenew()
	if _, err := Release(context.Background(), rdb, key, token); err != nil {
		log.Printf("锁释放错误: %s: %v", key, err)
	}

	return fnErr
}
