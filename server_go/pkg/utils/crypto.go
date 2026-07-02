package utils

import (
	"golang.org/x/crypto/bcrypt"
)

// HashBcrypt 生成 bcrypt 哈希
func HashBcrypt(password string) (string, error) {
	hash, err := bcrypt.GenerateFromPassword([]byte(password), bcrypt.DefaultCost)
	return string(hash), err
}

// CheckBcrypt 校验密码
func CheckBcrypt(password, hashed string) error {
	return bcrypt.CompareHashAndPassword([]byte(hashed), []byte(password))
}
