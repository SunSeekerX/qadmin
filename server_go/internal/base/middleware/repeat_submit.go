package middleware

import (
	"bytes"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"fmt"
	"hash"
	"io"
	"mime/multipart"
	"net/http"
	"os"
	"sort"
	"strconv"
	"strings"
	"time"

	"github.com/gin-gonic/gin"

	"server_go/internal/base/rediskey"
	"server_go/pkg/logger"
	rds "server_go/pkg/redis"
	"server_go/pkg/response"
	"server_go/pkg/uploadguard"
)

const repeatSubmitMemoryBytes = 10 << 20

// 请求大小仍由入口限制。大于内存阈值时，边计算摘要边暂存原文供下游读取。
func writeRepeatBodyDigest(hasher hash.Hash, req *http.Request) (func(), error) {
	original := req.Body
	defer original.Close()
	var reader io.Reader = original
	if req.ContentLength <= repeatSubmitMemoryBytes {
		raw, err := io.ReadAll(io.LimitReader(original, repeatSubmitMemoryBytes+1))
		if err != nil {
			return nil, err
		}
		if len(raw) <= repeatSubmitMemoryBytes {
			req.Body = io.NopCloser(bytes.NewReader(raw))
			_, _ = hasher.Write(bytes.TrimSpace(raw))
			return nil, nil
		}
		reader = io.MultiReader(bytes.NewReader(raw), original)
	}

	file, err := os.CreateTemp("", "repeat-submit-*")
	if err != nil {
		return nil, err
	}
	cleanup := func() {
		if err := errors.Join(file.Close(), os.Remove(file.Name())); err != nil {
			logger.L.Errorf("清理防重请求临时文件失败: %v", err)
		}
	}
	if _, err := io.Copy(io.MultiWriter(file, hasher), reader); err != nil {
		cleanup()
		return nil, err
	}
	if _, err := file.Seek(0, io.SeekStart); err != nil {
		cleanup()
		return nil, err
	}
	req.Body = io.NopCloser(file)
	return cleanup, nil
}

func writeMultipartDigest(hasher hash.Hash, form *multipart.Form) error {
	if form == nil {
		return nil
	}
	valKeys := make([]string, 0, len(form.Value))
	for k := range form.Value {
		valKeys = append(valKeys, k)
	}
	sort.Strings(valKeys)
	for _, k := range valKeys {
		_, _ = hasher.Write([]byte("v\x00" + k + "\x00"))
		for _, v := range form.Value[k] {
			_, _ = hasher.Write([]byte(v + "\x00"))
		}
	}
	fileKeys := make([]string, 0, len(form.File))
	for k := range form.File {
		fileKeys = append(fileKeys, k)
	}
	sort.Strings(fileKeys)
	for _, k := range fileKeys {
		_, _ = hasher.Write([]byte("f\x00" + k + "\x00"))
		for _, fh := range form.File[k] {
			_, _ = hasher.Write([]byte(fh.Filename + "\x00" + strconv.FormatInt(fh.Size, 10) + "\x00"))
			f, err := fh.Open()
			if err != nil {
				return err
			}
			_, copyErr := io.Copy(hasher, f)
			_ = f.Close()
			if copyErr != nil {
				return copyErr
			}
			_, _ = hasher.Write([]byte{0})
		}
	}
	return nil
}

// RepeatSubmit 原子防重复提交: interval 秒内相同请求被拒绝
func RepeatSubmit(interval int) gin.HandlerFunc {
	ttl := time.Duration(interval) * time.Second
	return func(c *gin.Context) {
		if c.GetBool("public") {
			c.Next()
			return
		}
		userID, _ := c.Get(CtxUserID)
		uid, _ := userID.(int)
		method := c.Request.Method
		path := c.Request.URL.Path

		hasher := sha256.New()
		_, _ = hasher.Write([]byte(method + "\x00" + path + "\x00" + c.Request.URL.RawQuery + "\x00"))
		if strings.HasPrefix(strings.ToLower(c.ContentType()), "multipart/") {
			if c.Request.ContentLength > uploadguard.MaxSingleBodySize {
				response.FailStatus(c, http.StatusRequestEntityTooLarge, 413, "请求体过大")
				c.Abort()
				return
			}
			uploadguard.LimitRequestBody(c, uploadguard.MaxSingleBodySize)
			if err := c.Request.ParseMultipartForm(repeatSubmitMemoryBytes); err != nil {
				if uploadguard.IsBodyTooLarge(err) {
					response.FailStatus(c, http.StatusRequestEntityTooLarge, 413, "请求体过大")
				} else {
					response.Fail(c, "请求校验失败")
				}
				c.Abort()
				return
			}
			if c.Request.MultipartForm != nil {
				defer func() {
					_ = c.Request.MultipartForm.RemoveAll()
				}()
			}
			if err := writeMultipartDigest(hasher, c.Request.MultipartForm); err != nil {
				response.Fail(c, "请求校验失败")
				c.Abort()
				return
			}
		} else if c.Request.Body != nil {
			cleanup, err := writeRepeatBodyDigest(hasher, c.Request)
			if err != nil {
				var fileErr *os.PathError
				var tooLarge *http.MaxBytesError
				if errors.As(err, &tooLarge) {
					response.FailStatus(c, http.StatusRequestEntityTooLarge, 413, "请求体过大")
				} else if errors.As(err, &fileErr) {
					logger.L.Errorf("暂存防重请求失败: %v", err)
					response.FailStatus(c, http.StatusInternalServerError, 500, "请求校验失败")
				} else {
					response.Fail(c, "请求校验失败")
				}
				c.Abort()
				return
			}
			if cleanup != nil {
				defer cleanup()
			}
		}

		dataHash := hex.EncodeToString(hasher.Sum(nil))
		key := rediskey.AdminRepeatSubmit(fmt.Sprintf("%d:%s:%s:%s", uid, method, path, dataHash))
		created, err := rds.Client.SetNX(c.Request.Context(), key, "1", ttl).Result()
		if err != nil {
			response.Fail(c, "请求校验失败")
			c.Abort()
			return
		}
		if !created {
			response.Fail(c, "请求过于频繁，请稍后重试")
			c.Abort()
			return
		}
		c.Next()
	}
}
