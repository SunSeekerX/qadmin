package file

import (
	"bytes"
	"context"
	"errors"
	"io"
	"net"
	"os"
	"path"
	"path/filepath"
	"strconv"
	"strings"
	"time"

	"github.com/aws/aws-sdk-go-v2/aws"
	awscreds "github.com/aws/aws-sdk-go-v2/credentials"
	"github.com/aws/aws-sdk-go-v2/service/s3"
	"github.com/jlaffaye/ftp"
	"github.com/pkg/sftp"
	"golang.org/x/crypto/ssh"

	"server_go/pkg/types"
	"server_go/pkg/uploadguard"
)

// 文件存储抽象，对齐 NestJS file_storage。
// local：本地磁盘；s3：S3 兼容（AWS/MinIO/阿里云 OSS/腾讯云 COS 等 S3 网关）；ftp/sftp：远程文件服务器。

// Storage 存储策略接口
type Storage interface {
	Upload(storagePath string, content []byte, mime string) (string, error)
	Delete(storagePath string) error
	GetContent(storagePath string) ([]byte, error)
}

// storageConfig 从 JSONMap 读取的存储参数（对齐 NestJS StorageConfig）
type storageConfig struct {
	BasePath                  string
	Domain                    string
	Endpoint                  string
	Region                    string
	Bucket                    string
	AccessKey                 string
	SecretKey                 string
	Host                      string
	Port                      int
	Username                  string
	Password                  string
	AllowSeparateTransferHost bool
}

func parseConfig(m types.JSONMap) storageConfig {
	str := func(k string) string {
		if v, ok := m[k]; ok {
			if s, ok := v.(string); ok {
				return s
			}
		}
		return ""
	}
	intv := func(k string) int {
		if v, ok := m[k]; ok {
			switch x := v.(type) {
			case float64:
				return int(x)
			case int:
				return x
			case string:
				n, _ := strconv.Atoi(x)
				return n
			}
		}
		return 0
	}
	boolv := func(k string) bool {
		if v, ok := m[k]; ok {
			b, _ := v.(bool)
			return b
		}
		return false
	}
	return storageConfig{
		BasePath: str("basePath"), Domain: str("domain"), Endpoint: str("endpoint"),
		Region: str("region"), Bucket: str("bucket"), AccessKey: str("accessKey"), SecretKey: str("secretKey"),
		Host: str("host"), Port: intv("port"), Username: str("username"), Password: str("password"),
		AllowSeparateTransferHost: boolv("allowSeparateTransferHost"),
	}
}

// 拼接远程路径：basePath + storagePath（POSIX 风格）
func joinPosix(basePath, storagePath string) string {
	base := strings.TrimRight(basePath, "/")
	rel := strings.TrimLeft(storagePath, "/")
	if base == "" {
		return rel
	}
	return base + "/" + rel
}

// 拼接访问 URL：domain + storagePath
func buildURL(cfg storageConfig, storagePath string) string {
	return strings.TrimRight(cfg.Domain, "/") + "/" + storagePath
}

// ========== local ==========

type localStorage struct{ cfg storageConfig }

func (l localStorage) Upload(storagePath string, content []byte, _mime string) (string, error) {
	full, err := uploadguard.SafeJoinWithin(l.cfg.BasePath, storagePath)
	if err != nil {
		return "", err
	}
	if err := os.MkdirAll(filepath.Dir(full), 0o755); err != nil {
		return "", err
	}
	if err := os.WriteFile(full, content, 0o640); err != nil {
		return "", err
	}
	url := strings.TrimRight(l.cfg.Domain, "/") + "/" + storagePath
	return strings.ReplaceAll(url, "\\", "/"), nil
}

func (l localStorage) Delete(storagePath string) error {
	full, err := uploadguard.SafeJoinWithin(l.cfg.BasePath, storagePath)
	if err != nil {
		return err
	}
	err = os.Remove(full)
	if err != nil && !os.IsNotExist(err) {
		return err
	}
	return nil
}

func (l localStorage) GetContent(storagePath string) ([]byte, error) {
	full, err := uploadguard.SafeJoinWithin(l.cfg.BasePath, storagePath)
	if err != nil {
		return nil, err
	}
	return os.ReadFile(full)
}

// ========== s3（S3 兼容网关）==========

type s3Storage struct{ cfg storageConfig }

func (s s3Storage) client() *s3.Client {
	region := s.cfg.Region
	if region == "" {
		region = "us-east-1"
	}
	return s3.New(s3.Options{
		Region:       region,
		BaseEndpoint: aws.String(s.cfg.Endpoint),
		Credentials:  awscreds.NewStaticCredentialsProvider(s.cfg.AccessKey, s.cfg.SecretKey, ""),
		UsePathStyle: true, // 对齐 NestJS forcePathStyle: true（MinIO/自建网关）
	})
}

func (s s3Storage) Upload(storagePath string, content []byte, mime string) (string, error) {
	ctx, cancel := context.WithTimeout(context.Background(), 30*time.Second)
	defer cancel()
	_, err := s.client().PutObject(ctx, &s3.PutObjectInput{
		Bucket:      &s.cfg.Bucket,
		Key:         &storagePath,
		Body:        bytes.NewReader(content),
		ContentType: &mime,
	})
	if err != nil {
		return "", err
	}
	base := s.cfg.Domain
	if base == "" {
		base = strings.TrimRight(s.cfg.Endpoint, "/") + "/" + s.cfg.Bucket
	}
	return strings.TrimRight(base, "/") + "/" + storagePath, nil
}

func (s s3Storage) Delete(storagePath string) error {
	ctx, cancel := context.WithTimeout(context.Background(), 30*time.Second)
	defer cancel()
	_, err := s.client().DeleteObject(ctx, &s3.DeleteObjectInput{Bucket: &s.cfg.Bucket, Key: &storagePath})
	return err
}

func (s s3Storage) GetContent(storagePath string) ([]byte, error) {
	ctx, cancel := context.WithTimeout(context.Background(), 30*time.Second)
	defer cancel()
	out, err := s.client().GetObject(ctx, &s3.GetObjectInput{Bucket: &s.cfg.Bucket, Key: &storagePath})
	if err != nil {
		return nil, err
	}
	defer out.Body.Close()
	return io.ReadAll(out.Body)
}

// ========== ftp ==========

type ftpStorage struct{ cfg storageConfig }

func (f ftpStorage) dial() (*ftp.ServerConn, error) {
	port := f.cfg.Port
	if port == 0 {
		port = 21
	}
	addr := net.JoinHostPort(f.cfg.Host, strconv.Itoa(port))
	opts := []ftp.DialOption{ftp.DialWithTimeout(10 * time.Second)}
	// 对齐 NestJS allowSeparateTransferHost：默认 false（防 FTP bounce/SSRF），仅显式置 true 放开
	if f.cfg.AllowSeparateTransferHost {
		opts = append(opts, ftp.DialWithDisabledEPSV(true))
	}
	conn, err := ftp.Dial(addr, opts...)
	if err != nil {
		return nil, err
	}
	if err := conn.Login(f.cfg.Username, f.cfg.Password); err != nil {
		conn.Quit()
		return nil, err
	}
	return conn, nil
}

func (f ftpStorage) Upload(storagePath string, content []byte, _mime string) (string, error) {
	conn, err := f.dial()
	if err != nil {
		return "", err
	}
	defer conn.Quit()
	remote := joinPosix(f.cfg.BasePath, storagePath)
	dir := path.Dir(remote)
	if dir != "." && dir != "/" {
		_ = makeFtpDirs(conn, dir)
	}
	if err := conn.Stor(remote, bytes.NewReader(content)); err != nil {
		return "", err
	}
	return buildURL(f.cfg, storagePath), nil
}

func (f ftpStorage) Delete(storagePath string) error {
	conn, err := f.dial()
	if err != nil {
		return err
	}
	defer conn.Quit()
	return conn.Delete(joinPosix(f.cfg.BasePath, storagePath))
}

func (f ftpStorage) GetContent(storagePath string) ([]byte, error) {
	conn, err := f.dial()
	if err != nil {
		return nil, err
	}
	defer conn.Quit()
	resp, err := conn.Retr(joinPosix(f.cfg.BasePath, storagePath))
	if err != nil {
		return nil, err
	}
	defer resp.Close()
	return io.ReadAll(resp)
}

// makeFtpDirs 逐级创建远程目录（FTP 无递归 mkdir）
func makeFtpDirs(conn *ftp.ServerConn, dir string) error {
	parts := strings.Split(strings.Trim(dir, "/"), "/")
	cur := ""
	for _, p := range parts {
		if p == "" {
			continue
		}
		cur += "/" + p
		_ = conn.MakeDir(cur)
	}
	return nil
}

// ========== sftp ==========

type sftpStorage struct{ cfg storageConfig }

func (s sftpStorage) connect() (*ssh.Client, *sftp.Client, error) {
	port := s.cfg.Port
	if port == 0 {
		port = 22
	}
	conf := &ssh.ClientConfig{
		User:            s.cfg.Username,
		Auth:            []ssh.AuthMethod{ssh.Password(s.cfg.Password)},
		HostKeyCallback: ssh.InsecureIgnoreHostKey(), // 与 NestJS ssh2-sftp-client 默认一致（不校验 host key）
		Timeout:         10 * time.Second,
	}
	addr := net.JoinHostPort(s.cfg.Host, strconv.Itoa(port))
	sshConn, err := ssh.Dial("tcp", addr, conf)
	if err != nil {
		return nil, nil, err
	}
	sc, err := sftp.NewClient(sshConn)
	if err != nil {
		sshConn.Close()
		return nil, nil, err
	}
	return sshConn, sc, nil
}

func (s sftpStorage) Upload(storagePath string, content []byte, _mime string) (string, error) {
	sshConn, sc, err := s.connect()
	if err != nil {
		return "", err
	}
	defer sshConn.Close()
	defer sc.Close()
	remote := joinPosix(s.cfg.BasePath, storagePath)
	if dir := path.Dir(remote); dir != "." {
		_ = sc.MkdirAll(dir)
	}
	w, err := sc.Create(remote)
	if err != nil {
		return "", err
	}
	defer w.Close()
	if _, err := w.Write(content); err != nil {
		return "", err
	}
	return buildURL(s.cfg, storagePath), nil
}

func (s sftpStorage) Delete(storagePath string) error {
	sshConn, sc, err := s.connect()
	if err != nil {
		return err
	}
	defer sshConn.Close()
	defer sc.Close()
	return sc.Remove(joinPosix(s.cfg.BasePath, storagePath))
}

func (s sftpStorage) GetContent(storagePath string) ([]byte, error) {
	sshConn, sc, err := s.connect()
	if err != nil {
		return nil, err
	}
	defer sshConn.Close()
	defer sc.Close()
	r, err := sc.Open(joinPosix(s.cfg.BasePath, storagePath))
	if err != nil {
		return nil, err
	}
	defer r.Close()
	return io.ReadAll(r)
}

// createStorage 按存储类型构造策略，对齐 NestJS createStorage
func createStorage(storage string, config types.JSONMap) Storage {
	cfg := parseConfig(config)
	switch storage {
	case "s3":
		return s3Storage{cfg: cfg}
	case "ftp":
		return ftpStorage{cfg: cfg}
	case "sftp":
		return sftpStorage{cfg: cfg}
	case "local", "":
		return localStorage{cfg: cfg}
	default:
		return unsupportedStorage{kind: storage}
	}
}

// unsupportedStorage 未知存储类型兜底
type unsupportedStorage struct{ kind string }

func (u unsupportedStorage) Upload(string, []byte, string) (string, error) {
	return "", errors.New("未知存储类型[" + u.kind + "]")
}
func (u unsupportedStorage) Delete(string) error { return nil }
func (u unsupportedStorage) GetContent(string) ([]byte, error) {
	return nil, errors.New("未知存储类型[" + u.kind + "]")
}
