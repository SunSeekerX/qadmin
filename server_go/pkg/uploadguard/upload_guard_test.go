package uploadguard

import (
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"

	"github.com/gin-gonic/gin"
)

var (
	validPNG  = []byte{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 'I', 'H', 'D', 'R'}
	validJPEG = []byte{0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 'J', 'F', 'I', 'F', 0x00}
	validPDF  = []byte("%PDF-1.7\n1 0 obj\n<<>>\nendobj\n")
	validZIP  = []byte{'P', 'K', 0x03, 0x04, 0x14, 0x00, 0x00, 0x00}
)

func TestValidateRawBytesRejectsDangerousExtensionsAndSpoofedContent(t *testing.T) {
	dangerousNames := []string{
		"evil.html", "evil.htm", "evil.svg", "evil.js", "evil.mjs",
		"evil.xml", "evil.xhtml", "evil.php", "evil.jsp", "evil.asp",
		"evil.sh", "evil.exe", "noext", "../evil.html",
	}
	for _, name := range dangerousNames {
		if _, err := ValidateRawBytes(name, []byte("hello"), KindCommon, MaxUploadSize); err == nil {
			t.Fatalf("expected dangerous extension %q to be rejected", name)
		}
	}

	// 伪装 SVG/HTML 改名为 .png / .txt 必须拦截
	if _, err := ValidateRawBytes("avatar.png", []byte("<svg xmlns='http://www.w3.org/2000/svg'><script>alert(1)</script></svg>"), KindAvatar, MaxUploadSize); err == nil {
		t.Fatal("expected SVG disguised as .png to be rejected")
	}
	if _, err := ValidateRawBytes("doc.txt", []byte("<!DOCTYPE html><html><script>alert(1)</script></html>"), KindCommon, MaxUploadSize); err == nil {
		t.Fatal("expected HTML disguised as .txt to be rejected")
	}
	if _, err := ValidateRawBytes("doc.pdf", validPNG, KindCommon, MaxUploadSize); err == nil {
		t.Fatal("expected PNG disguised as .pdf to be rejected")
	}
	// 头像不允许非图片
	if _, err := ValidateRawBytes("a.pdf", validPDF, KindAvatar, MaxUploadSize); err == nil {
		t.Fatal("expected .pdf to be rejected for KindAvatar")
	}
	// 超出 20MB 上限必须拦截
	if _, err := ValidateRawBytes("big.txt", make([]byte, MaxUploadSize+1), KindCommon, MaxUploadSize); err == nil {
		t.Fatal("expected oversized upload to be rejected")
	}
}

func TestValidateRawBytesAcceptsLegitimateFilesAndSanitizesFilename(t *testing.T) {
	vf, err := ValidateRawBytes(`../../evil\dir\my_avatar.PNG`, validPNG, KindAvatar, MaxUploadSize)
	if err != nil {
		t.Fatalf("valid PNG rejected: %v", err)
	}
	if vf.OriginalName != "my_avatar.PNG" || vf.Ext != ".png" || vf.SafeMIME != "image/png" {
		t.Fatalf("unexpected validated file metadata: %+v", vf)
	}
	if _, err := ValidateRawBytes("photo.jpg", validJPEG, KindAvatar, MaxUploadSize); err != nil {
		t.Fatalf("valid JPEG rejected: %v", err)
	}
	if _, err := ValidateRawBytes("report.pdf", validPDF, KindCommon, MaxUploadSize); err != nil {
		t.Fatalf("valid PDF rejected: %v", err)
	}
	if _, err := ValidateRawBytes("users.xlsx", validZIP, KindExcel, MaxUploadSize); err != nil {
		t.Fatalf("valid XLSX rejected: %v", err)
	}
	if _, err := ValidateRawBytes("notes.txt", []byte("plain text line 1\nline 2\n"), KindCommon, MaxUploadSize); err != nil {
		t.Fatalf("valid TXT rejected: %v", err)
	}
}

func TestSafeJoinWithinBlocksPathTraversal(t *testing.T) {
	base := t.TempDir()
	if _, err := SafeJoinWithin(base, "../../etc/passwd"); err == nil {
		t.Fatal("expected path traversal to be rejected")
	}
	full, err := SafeJoinWithin(base, "2026-01-01/safe.png")
	if err != nil {
		t.Fatalf("safe join failed: %v", err)
	}
	if !strings.HasPrefix(full, base) {
		t.Fatalf("joined path %q escaped base %q", full, base)
	}
}

func TestStaticSecurityHeaders(t *testing.T) {
	gin.SetMode(gin.TestMode)
	dir := t.TempDir()
	if err := os.WriteFile(filepath.Join(dir, "pic.png"), validPNG, 0o640); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(dir, "doc.pdf"), validPDF, 0o640); err != nil {
		t.Fatal(err)
	}

	r := gin.New()
	ug := r.Group("/upload")
	ug.Use(StaticSecurityHeaders())
	ug.Static("/", dir)

	// 图片：带 nosniff + sandbox CSP，不强制 attachment
	w1 := httptest.NewRecorder()
	r.ServeHTTP(w1, httptest.NewRequest(http.MethodGet, "/upload/pic.png", nil))
	if w1.Header().Get("X-Content-Type-Options") != "nosniff" {
		t.Fatalf("missing nosniff header")
	}
	if !strings.Contains(w1.Header().Get("Content-Security-Policy"), "sandbox") {
		t.Fatalf("missing sandbox CSP: %q", w1.Header().Get("Content-Security-Policy"))
	}
	if w1.Header().Get("Content-Disposition") != "" {
		t.Fatalf("image should not force attachment, got %q", w1.Header().Get("Content-Disposition"))
	}

	// 非图片：强制 Content-Disposition: attachment
	w2 := httptest.NewRecorder()
	r.ServeHTTP(w2, httptest.NewRequest(http.MethodGet, "/upload/doc.pdf", nil))
	if w2.Header().Get("X-Content-Type-Options") != "nosniff" {
		t.Fatalf("missing nosniff header on pdf")
	}
	if w2.Header().Get("Content-Disposition") != "attachment" {
		t.Fatalf("expected attachment disposition on pdf, got %q", w2.Header().Get("Content-Disposition"))
	}
}
