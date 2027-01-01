package uploadguard

import (
	"bytes"
	"errors"
	"fmt"
	"io"
	"mime/multipart"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"time"
	"unicode"

	"github.com/gin-gonic/gin"
	"github.com/google/uuid"
)

const (
	// MaxUploadSize 单文件上传大小上限（20MB），对齐 NestJS UPLOAD_MAX_FILE_SIZE / Rust MAX_UPLOAD_SIZE
	MaxUploadSize int64 = 20 << 20
	// MaxSingleBodySize 单文件 multipart 请求体硬上限（20MB + 1MB 表单开销）
	MaxSingleBodySize int64 = MaxUploadSize + (1 << 20)
	// MaxBatchFiles 多文件单次上传最大文件数
	MaxBatchFiles = 20
	// MaxBatchBodySize 多文件 multipart 请求体硬上限（64MB）
	MaxBatchBodySize int64 = 64 << 20
)

// Kind 指定上传业务类别对应的白名单策略
type Kind string

const (
	KindCommon Kind = "common" // 通用文件：图片 + 常见文档
	KindAvatar Kind = "avatar" // 头像：仅安全图片格式
	KindExcel  Kind = "excel"  // 表格导入：仅 Excel/CSV
)

// safeImageExts 允许作为静态图片内联展示的安全图片扩展名
var safeImageExts = map[string]string{
	".jpg":  "image/jpeg",
	".jpeg": "image/jpeg",
	".png":  "image/png",
	".gif":  "image/gif",
	".webp": "image/webp",
	".bmp":  "image/bmp",
	".ico":  "image/x-icon",
}

// avatarAllowedExts 头像严格白名单（仅常见安全位图格式，禁止 SVG/HTML/可执行等）
var avatarAllowedExts = map[string]string{
	".jpg":  "image/jpeg",
	".jpeg": "image/jpeg",
	".png":  "image/png",
	".gif":  "image/gif",
	".webp": "image/webp",
}

// commonAllowedExts 通用上传扩展名白名单（与 NestJS uploadFileFilter / Rust ALLOWED_EXTS 对齐），
// 严格禁止 .html/.htm/.svg/.js/.mjs/.xml/.xhtml/.php/.jsp/.asp/.sh/.exe 等危险文件与无扩展名文件。
var commonAllowedExts = map[string]string{
	".jpg":  "image/jpeg",
	".jpeg": "image/jpeg",
	".png":  "image/png",
	".gif":  "image/gif",
	".webp": "image/webp",
	".bmp":  "image/bmp",
	".ico":  "image/x-icon",
	".pdf":  "application/pdf",
	".doc":  "application/msword",
	".docx": "application/vnd.openxmlformats-officedocument.wordprocessingml.document",
	".xls":  "application/vnd.ms-excel",
	".xlsx": "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet",
	".ppt":  "application/vnd.ms-powerpoint",
	".pptx": "application/vnd.openxmlformats-officedocument.presentationml.presentation",
	".csv":  "text/csv",
	".txt":  "text/plain",
	".zip":  "application/zip",
}

// excelAllowedExts 表格导入白名单
var excelAllowedExts = map[string]string{
	".xlsx": "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet",
	".xls":  "application/vnd.ms-excel",
	".csv":  "text/csv",
}

// ValidatedFile 经过体积、扩展名、魔数与文件名净化校验的上传文件
type ValidatedFile struct {
	OriginalName string // 净化后的纯展示文件名（不含路径段/控制字符）
	Ext          string // 已验证的小写扩展名（带点）
	SafeMIME     string // 服务端按白名单推导的安全 MIME（不信任客户端 Content-Type）
	Content      []byte // 已读入并校验通过的完整文件内容
}

// LimitRequestBody 为当前请求挂载 http.MaxBytesReader 硬限制
func LimitRequestBody(c *gin.Context, maxBytes int64) {
	if c == nil || c.Request == nil || c.Request.Body == nil || maxBytes <= 0 {
		return
	}
	c.Request.Body = http.MaxBytesReader(c.Writer, c.Request.Body, maxBytes)
}

// IsBodyTooLarge 判断错误是否由 http.MaxBytesReader 超限触发
func IsBodyTooLarge(err error) bool {
	if err == nil {
		return false
	}
	var maxErr *http.MaxBytesError
	return errors.As(err, &maxErr) || strings.Contains(err.Error(), "http: request body too large")
}

// SanitizeFilename 剥离路径段、斜杠、空字节与控制字符，返回安全展示文件名
func SanitizeFilename(name string) string {
	s := strings.ReplaceAll(name, "\\", "/")
	s = strings.Map(func(r rune) rune {
		if r == 0 || unicode.IsControl(r) {
			return -1
		}
		return r
	}, s)
	base := filepath.Base(strings.TrimSpace(s))
	base = strings.ReplaceAll(base, "..", "")
	if base == "" || base == "." || base == "/" {
		return "file"
	}
	return base
}

func allowedMapFor(kind Kind) map[string]string {
	switch kind {
	case KindAvatar:
		return avatarAllowedExts
	case KindExcel:
		return excelAllowedExts
	default:
		return commonAllowedExts
	}
}

// ValidateExtension 校验净化后文件名的扩展名是否在指定白名单内（不信任客户端 Content-Type）
func ValidateExtension(originalName string, kind Kind) (safeName, ext, safeMIME string, err error) {
	safeName = SanitizeFilename(originalName)
	ext = strings.ToLower(strings.TrimSpace(filepath.Ext(safeName)))
	allowed := allowedMapFor(kind)
	if ext == "" {
		return "", "", "", errors.New("不支持的上传文件类型: 无扩展名")
	}
	mime, ok := allowed[ext]
	if !ok {
		return "", "", "", fmt.Errorf("不支持的上传文件类型: %s", ext)
	}
	return safeName, ext, mime, nil
}

// ReadAndValidate 读取 multipart 文件并执行大小上限、扩展名白名单与魔数一致性校验
func ReadAndValidate(fh *multipart.FileHeader, kind Kind, maxBytes int64) (*ValidatedFile, error) {
	if fh == nil {
		return nil, errors.New("请选择文件")
	}
	if maxBytes <= 0 {
		maxBytes = MaxUploadSize
	}
	if fh.Size > maxBytes {
		return nil, fmt.Errorf("文件大小超过 %dMB 限制", maxBytes>>20)
	}
	safeName, ext, safeMIME, err := ValidateExtension(fh.Filename, kind)
	if err != nil {
		return nil, err
	}
	src, err := fh.Open()
	if err != nil {
		return nil, errors.New("读取上传文件失败")
	}
	defer src.Close()

	raw, err := io.ReadAll(io.LimitReader(src, maxBytes+1))
	if err != nil {
		if IsBodyTooLarge(err) {
			return nil, fmt.Errorf("文件大小超过 %dMB 限制", maxBytes>>20)
		}
		return nil, errors.New("读取上传文件失败")
	}
	return ValidateBytes(safeName, raw, kind, maxBytes, ext, safeMIME)
}

// ValidateRawBytes 对已读入内存的字节执行扩展名白名单、大小上限和魔数一致性校验
func ValidateRawBytes(originalName string, raw []byte, kind Kind, maxBytes int64) (*ValidatedFile, error) {
	if maxBytes <= 0 {
		maxBytes = MaxUploadSize
	}
	safeName, ext, safeMIME, err := ValidateExtension(originalName, kind)
	if err != nil {
		return nil, err
	}
	return ValidateBytes(safeName, raw, kind, maxBytes, ext, safeMIME)
}

func ValidateBytes(safeName string, raw []byte, kind Kind, maxBytes int64, ext, safeMIME string) (*ValidatedFile, error) {
	if int64(len(raw)) > maxBytes {
		return nil, fmt.Errorf("文件大小超过 %dMB 限制", maxBytes>>20)
	}
	if len(raw) == 0 {
		return nil, errors.New("文件内容不能为空")
	}
	if !matchMagicBytes(ext, raw) {
		return nil, fmt.Errorf("文件内容与扩展名 %s 不匹配或包含危险内容", ext)
	}
	return &ValidatedFile{
		OriginalName: safeName,
		Ext:          ext,
		SafeMIME:     safeMIME,
		Content:      raw,
	}, nil
}

// hasDangerousActiveMarkup 检测前 512 字节是否含 HTML/SVG/XML/Script/PHP 等主动脚本标记
func hasDangerousActiveMarkup(raw []byte) bool {
	sample := raw
	if len(sample) > 512 {
		sample = sample[:512]
	}
	// 去除 UTF-8 BOM
	sample = bytes.TrimPrefix(sample, []byte{0xEF, 0xBB, 0xBF})
	head := strings.ToLower(strings.TrimSpace(string(sample)))
	dangerousPrefixes := []string{
		"<!doctype", "<html", "<svg", "<?xml", "<?php", "<script", "<iframe", "<object", "<embed",
	}
	for _, p := range dangerousPrefixes {
		if strings.HasPrefix(head, p) {
			return true
		}
	}
	return strings.Contains(head, "<script") || strings.Contains(head, "<svg") || strings.Contains(head, "<?php")
}

// matchMagicBytes 校验 http.DetectContentType 与文件头魔数是否与扩展名一致，阻断伪装 SVG/HTML/JS/可执行文件
func matchMagicBytes(ext string, raw []byte) bool {
	detected := strings.ToLower(strings.TrimSpace(http.DetectContentType(raw)))
	for _, banned := range []string{
		"text/html",
		"image/svg",
		"application/javascript",
		"text/javascript",
		"text/xml",
		"application/xml",
		"application/xhtml",
	} {
		if strings.Contains(detected, banned) {
			return false
		}
	}

	switch ext {
	case ".jpg", ".jpeg":
		return len(raw) >= 3 && raw[0] == 0xFF && raw[1] == 0xD8 && raw[2] == 0xFF &&
			strings.HasPrefix(detected, "image/jpeg")
	case ".png":
		return len(raw) >= 8 && bytes.Equal(raw[:8], []byte{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A}) &&
			strings.HasPrefix(detected, "image/png")
	case ".gif":
		return len(raw) >= 6 && (bytes.HasPrefix(raw, []byte("GIF87a")) || bytes.HasPrefix(raw, []byte("GIF89a"))) &&
			strings.HasPrefix(detected, "image/gif")
	case ".webp":
		return len(raw) >= 12 && bytes.Equal(raw[:4], []byte("RIFF")) && bytes.Equal(raw[8:12], []byte("WEBP")) &&
			strings.HasPrefix(detected, "image/webp")
	case ".bmp":
		return len(raw) >= 2 && raw[0] == 'B' && raw[1] == 'M' &&
			strings.HasPrefix(detected, "image/bmp")
	case ".ico":
		return len(raw) >= 4 &&
			((raw[0] == 0x00 && raw[1] == 0x00 && raw[2] == 0x01 && raw[3] == 0x00) ||
				(raw[0] == 0x00 && raw[1] == 0x00 && raw[2] == 0x02 && raw[3] == 0x00))
	case ".pdf":
		return bytes.HasPrefix(raw, []byte("%PDF-")) && strings.HasPrefix(detected, "application/pdf")
	case ".zip", ".docx", ".xlsx", ".pptx":
		return isZipMagic(raw)
	case ".doc", ".xls", ".ppt":
		return isOLE2Magic(raw) || isZipMagic(raw)
	case ".txt", ".csv":
		if hasDangerousActiveMarkup(raw) {
			return false
		}
		if bytes.IndexByte(raw[:min(len(raw), 4096)], 0) >= 0 {
			return false
		}
		return strings.HasPrefix(detected, "text/plain") || strings.HasPrefix(detected, "application/octet-stream")
	default:
		return false
	}
}

func isZipMagic(raw []byte) bool {
	if len(raw) < 4 {
		return false
	}
	return bytes.HasPrefix(raw, []byte{'P', 'K', 0x03, 0x04}) ||
		bytes.HasPrefix(raw, []byte{'P', 'K', 0x05, 0x06}) ||
		bytes.HasPrefix(raw, []byte{'P', 'K', 0x07, 0x08})
}

func isOLE2Magic(raw []byte) bool {
	return len(raw) >= 8 && bytes.Equal(raw[:8], []byte{0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1})
}

// SafeJoinWithin 确保 relPath 拼接在 baseDir 内部，阻止路径穿越（.. / 绝对路径逃逸）
func SafeJoinWithin(baseDir, relPath string) (string, error) {
	if strings.ContainsRune(relPath, 0) {
		return "", errors.New("非法文件路径")
	}
	cleanBase, err := filepath.Abs(filepath.Clean(baseDir))
	if err != nil {
		return "", errors.New("存储根目录无效")
	}
	cleanRel := strings.ReplaceAll(relPath, "\\", "/")
	cleanRel = strings.TrimLeft(cleanRel, "/")
	full, err := filepath.Abs(filepath.Join(cleanBase, filepath.FromSlash(cleanRel)))
	if err != nil {
		return "", errors.New("文件路径无效")
	}
	rel, err := filepath.Rel(cleanBase, full)
	if err != nil || rel == ".." || strings.HasPrefix(rel, ".."+string(filepath.Separator)) || filepath.IsAbs(rel) {
		return "", errors.New("检测到路径穿越，拒绝访问")
	}
	return full, nil
}

// SaveValidatedToLocal 将已校验的文件以 UUID + 已验证扩展名安全落盘至 uploadDir/<dateDir>/
func SaveValidatedToLocal(uploadDir string, vf *ValidatedFile) (savePath, urlPath string, err error) {
	if vf == nil {
		return "", "", errors.New("文件为空")
	}
	if uploadDir == "" {
		uploadDir = "uploads"
	}
	dateDir := time.Now().Format("2006-01-02")
	fileName := strings.ReplaceAll(uuid.New().String(), "-", "") + vf.Ext
	relPath := dateDir + "/" + fileName

	savePath, err = SafeJoinWithin(uploadDir, relPath)
	if err != nil {
		return "", "", err
	}
	if err = os.MkdirAll(filepath.Dir(savePath), 0o755); err != nil {
		return "", "", fmt.Errorf("创建目录失败: %w", err)
	}
	if err = os.WriteFile(savePath, vf.Content, 0o640); err != nil {
		return "", "", fmt.Errorf("保存文件失败: %w", err)
	}
	urlPath = fmt.Sprintf("/upload/%s/%s", dateDir, fileName)
	return savePath, urlPath, nil
}

// IsSafeInlineImageExt 判断扩展名是否属于可安全内联展示的位图图片（不含 SVG）
func IsSafeInlineImageExt(ext string) bool {
	_, ok := safeImageExts[strings.ToLower(strings.TrimSpace(ext))]
	return ok
}

// StaticSecurityHeaders 为 /upload 静态托管目录追加安全响应头：
// - X-Content-Type-Options: nosniff
// - Content-Security-Policy: default-src 'none'; sandbox（禁止同源脚本执行）
// - 非安全位图图片一律附加 Content-Disposition: attachment（防浏览器内联渲染 PDF/HTML/TXT 等）
func StaticSecurityHeaders() gin.HandlerFunc {
	return func(c *gin.Context) {
		c.Header("X-Content-Type-Options", "nosniff")
		c.Header("Content-Security-Policy", "default-src 'none'; sandbox")
		ext := strings.ToLower(filepath.Ext(c.Request.URL.Path))
		if !IsSafeInlineImageExt(ext) {
			c.Header("Content-Disposition", "attachment")
		}
		c.Next()
	}
}
