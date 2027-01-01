package proxyhandler

import (
	"context"
	"crypto/tls"
	"encoding/json"
	"strconv"
	"time"

	"github.com/gin-gonic/gin"

	proxymodel "server_go/internal/biz/proxy_pool/model"
	proxyrediskey "server_go/internal/biz/proxy_pool/rediskey"
	rds "server_go/pkg/redis"
	"server_go/pkg/response"
	"server_go/pkg/ssrfguard"
	"server_go/pkg/types"
)

// ========== TLS 指纹配置 ==========

// ListTlsProfiles GET /proxy/tls-profiles/list
func (h *ProxyHandler) ListTlsProfiles(c *gin.Context) {
	var profiles []proxymodel.TlsFingerprintProfile
	if err := h.pool(c).ProfileQuery().Order("sort ASC, id ASC").Find(&profiles).Error; err != nil {
		response.Fail(c, "查询失败: "+err.Error())
		return
	}
	response.Ok(c, map[string]interface{}{"rows": profiles})
}

// GetTlsProfile GET /proxy/tls-profiles/:id
func (h *ProxyHandler) GetTlsProfile(c *gin.Context) {
	id, err := strconv.Atoi(c.Param("id"))
	if err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	var profile proxymodel.TlsFingerprintProfile
	if err := h.pool(c).ProfileQuery().Where("id = ?", id).First(&profile).Error; err != nil {
		proxyFailure(c, err, "查询失败")
		return
	}
	response.Ok(c, profile)
}

// CreateTlsProfile POST /proxy/tls-profiles
func (h *ProxyHandler) CreateTlsProfile(c *gin.Context) {
	var profile proxymodel.TlsFingerprintProfile
	if err := c.ShouldBindJSON(&profile); err != nil {
		response.Fail(c, "参数校验失败: "+err.Error())
		return
	}
	if profile.Name == "" {
		response.ValidationFailed(c, "名称不能为空")
		return
	}
	now := time.Now()
	profile.ID = 0
	profile.TenantID = h.pool(c).TenantID()
	profile.IsBuiltin = 0
	profile.Status = 1
	ft := types.FlexTime{now}
	profile.CreateTime = &ft
	profile.UpdateTime = &ft
	if err := h.pool(c).DB.Select("tenant_id", "name", "description", "ciphers", "ecdh_curve", "sigalgs", "alpn_protocols", "min_version", "max_version", "is_builtin", "status", "sort", "create_time", "update_time").Create(&profile).Error; err != nil {
		response.Fail(c, "创建失败: "+err.Error())
		return
	}
	notifyTlsChanged()
	response.Created(c, map[string]interface{}{"id": profile.ID, "message": "创建成功"})
}

// UpdateTlsProfile PUT /proxy/tls-profiles/:id
func (h *ProxyHandler) UpdateTlsProfile(c *gin.Context) {
	id, err := strconv.Atoi(c.Param("id"))
	if err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	var req map[string]interface{}
	if err := c.ShouldBindJSON(&req); err != nil {
		response.Fail(c, "参数校验失败")
		return
	}
	var existing proxymodel.TlsFingerprintProfile
	if err := h.pool(c).Query().First(&existing, id).Error; err != nil {
		proxyFailure(c, err, "查询失败")
		return
	}
	updates := camelToSnakeMap(req)
	updates["update_time"] = time.Now()
	delete(updates, "id")
	delete(updates, "is_builtin")
	delete(updates, "create_time")
	delete(updates, "tenant_id")
	delete(updates, "tenantId")
	// JSON 列必须序列化为字符串（GORM raw map Updates 不会自动序列化）
	for _, jsonCol := range []string{"alpn_protocols", "cipher_suites", "supported_versions", "extensions", "cert_compression_algos", "key_shares", "signature_algorithms", "supported_groups"} {
		if v, ok := updates[jsonCol]; ok && v != nil {
			b, _ := json.Marshal(v)
			updates[jsonCol] = string(b)
		}
	}
	if err := h.pool(c).Query().Model(&proxymodel.TlsFingerprintProfile{}).Where("id = ?", id).Updates(updates).Error; err != nil {
		response.Fail(c, "更新失败: "+err.Error())
		return
	}
	notifyTlsChanged()
	response.Ok(c, map[string]interface{}{"message": "更新成功"})
}

// DeleteTlsProfile DELETE /proxy/tls-profiles/:id
func (h *ProxyHandler) DeleteTlsProfile(c *gin.Context) {
	id, err := strconv.Atoi(c.Param("id"))
	if err != nil {
		response.ValidationFailed(c, "参数错误")
		return
	}
	var profile proxymodel.TlsFingerprintProfile
	if err := h.pool(c).Query().Where("id = ?", id).First(&profile).Error; err != nil {
		proxyFailure(c, err, "查询失败")
		return
	}
	if profile.IsBuiltin == 1 {
		response.Fail(c, "内置配置不可删除")
		return
	}
	if err := h.pool(c).Query().Delete(&proxymodel.TlsFingerprintProfile{}, id).Error; err != nil {
		response.Fail(c, "删除失败: "+err.Error())
		return
	}
	notifyTlsChanged()
	response.Ok(c, map[string]interface{}{"message": "删除成功"})
}

// notifyTlsChanged 广播 TLS 指纹变更：INCR 版本号 + PUBLISH 信号频道（对齐 NestJS notifyChanged）
// 各后端订阅方收到后全量 reload，丢消息由版本轮询兜底
func notifyTlsChanged() {
	if rds.Client == nil {
		return
	}
	ctx := context.Background()
	version, err := rds.Client.Incr(ctx, proxyrediskey.TlsFingerprintVersionKey).Result()
	if err != nil {
		return
	}
	rds.Client.Publish(ctx, proxyrediskey.TlsFingerprintChangedChannel, strconv.FormatInt(version, 10))
}

// TestTlsProfile POST /proxy/tls-profiles/test
func (h *ProxyHandler) TestTlsProfile(c *gin.Context) {
	var req TestTlsProfileReq
	if err := c.ShouldBindJSON(&req); err != nil {
		response.Fail(c, "参数校验失败")
		return
	}
	if req.Host == "" {
		response.ValidationFailed(c, "host 不能为空")
		return
	}
	if req.Port <= 0 {
		req.Port = 443
	}
	if req.Port > 65535 {
		response.ValidationFailed(c, "port 必须在 1-65535 之间")
		return
	}
	cleanHost, err := ssrfguard.CleanHost(req.Host)
	if err != nil {
		response.Fail(c, err.Error())
		return
	}

	tlsCfg := &tls.Config{
		ServerName:         cleanHost,
		InsecureSkipVerify: false,
	}

	if req.ProfileID != nil && *req.ProfileID > 0 {
		var profile proxymodel.TlsFingerprintProfile
		if err := h.pool(c).ProfileQuery().Where("id = ?", *req.ProfileID).First(&profile).Error; err != nil {
			proxyFailure(c, err, "查询失败")
			return
		}
		if profile.MinVersion != nil {
			switch *profile.MinVersion {
			case "TLSv1.2":
				tlsCfg.MinVersion = tls.VersionTLS12
			case "TLSv1.3":
				tlsCfg.MinVersion = tls.VersionTLS13
			}
		}
		if profile.MaxVersion != nil {
			switch *profile.MaxVersion {
			case "TLSv1.2":
				tlsCfg.MaxVersion = tls.VersionTLS12
			case "TLSv1.3":
				tlsCfg.MaxVersion = tls.VersionTLS13
			}
		}
	}

	conn, err := ssrfguard.SafeDialTLS(c.Request.Context(), cleanHost, req.Port, 10*time.Second, tlsCfg)
	if err != nil {
		if ssrfguard.IsBlocked(err) {
			response.Fail(c, err.Error())
			return
		}
		response.Ok(c, map[string]interface{}{
			"error": err.Error(), "protocol": "", "cipher": "", "authorized": false,
		})
		return
	}
	defer conn.Close()

	state := conn.ConnectionState()
	protocol := ""
	switch state.Version {
	case tls.VersionTLS10:
		protocol = "TLSv1.0"
	case tls.VersionTLS11:
		protocol = "TLSv1.1"
	case tls.VersionTLS12:
		protocol = "TLSv1.2"
	case tls.VersionTLS13:
		protocol = "TLSv1.3"
	}
	cipher := tls.CipherSuiteName(state.CipherSuite)

	response.Ok(c, map[string]interface{}{
		"protocol":   protocol,
		"cipher":     cipher,
		"authorized": len(state.PeerCertificates) > 0 && state.PeerCertificates[0].IsCA == false,
	})
}

