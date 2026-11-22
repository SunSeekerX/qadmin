package mail

import (
	"crypto/tls"
	"fmt"
	"net/smtp"
	"strings"

	"server_go/internal/base/mail/model"
)

// SendResult 邮件发送结果，对齐 NestJS MailSendResult
type SendResult struct {
	Success bool   `json:"success"`
	Error   string `json:"error,omitempty"`
}

// sendMail 走 SMTP 发信，对齐 NestJS mail_sender。
// ssl=1 用隐式 TLS（端口 465 常见），否则明文连接 + 尽力 STARTTLS。
func sendMail(account *model.MailAccount, to, subject, htmlBody, nickname string) SendResult {
	addr := fmt.Sprintf("%s:%d", account.Host, account.Port)
	from := account.Mail
	header := buildHeader(from, nickname, to, subject)
	msg := []byte(header + "\r\n" + htmlBody)
	auth := smtp.PlainAuth("", account.Username, account.Password, account.Host)

	var err error
	if account.SSL == "1" {
		err = sendImplicitTLS(addr, account.Host, auth, from, to, msg)
	} else {
		err = smtp.SendMail(addr, auth, from, []string{to}, msg)
	}
	if err != nil {
		return SendResult{Success: false, Error: err.Error()}
	}
	return SendResult{Success: true}
}

func buildHeader(from, nickname, to, subject string) string {
	fromHeader := from
	if nickname != "" {
		fromHeader = fmt.Sprintf("%s <%s>", nickname, from)
	}
	var b strings.Builder
	fmt.Fprintf(&b, "From: %s\r\n", fromHeader)
	fmt.Fprintf(&b, "To: %s\r\n", to)
	fmt.Fprintf(&b, "Subject: %s\r\n", subject)
	b.WriteString("MIME-Version: 1.0\r\n")
	b.WriteString("Content-Type: text/html; charset=UTF-8\r\n")
	return b.String()
}

// sendImplicitTLS 隐式 TLS 连接（端口 465）：先 tls.Dial，再走 SMTP 协议
func sendImplicitTLS(addr, host string, auth smtp.Auth, from, to string, msg []byte) error {
	conn, err := tls.Dial("tcp", addr, &tls.Config{ServerName: host})
	if err != nil {
		return err
	}
	client, err := smtp.NewClient(conn, host)
	if err != nil {
		return err
	}
	defer client.Close()
	if err := client.Auth(auth); err != nil {
		return err
	}
	if err := client.Mail(from); err != nil {
		return err
	}
	if err := client.Rcpt(to); err != nil {
		return err
	}
	w, err := client.Data()
	if err != nil {
		return err
	}
	if _, err := w.Write(msg); err != nil {
		return err
	}
	if err := w.Close(); err != nil {
		return err
	}
	return client.Quit()
}
