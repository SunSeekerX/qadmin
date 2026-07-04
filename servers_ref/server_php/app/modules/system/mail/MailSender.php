<?php

namespace app\modules\system\mail;

use app\common\Logger;

// 邮件发送（等价 NestJS mail_sender.ts）。无 nodemailer 等价依赖，改用原生 socket SMTP 实现到协议边界
// 绝不抛出：所有异常捕获进 {success:false,error}，打印完整堆栈到 stderr（对齐 console.error(e)）
class MailSender
{
    // 发送：secure=(ssl==='1') 时 465 隐式 TLS，否则尝试 STARTTLS；AUTH LOGIN；正文按 HTML 发送
    // from = nickname 非空 ? "昵称" <发件邮箱> : 发件邮箱（nickname 来自模板）
    public static function sendMail(object $account, string $to, string $subject, string $html, string $nickname = ''): array
    {
        try {
            $host = (string) $account->host;
            $port = (int) $account->port;
            $secure = ((string) $account->ssl) === '1';
            $fromMail = (string) $account->mail;
            $from = $nickname !== '' ? "\"{$nickname}\" <{$fromMail}>" : $fromMail;

            $transport = $secure ? "ssl://{$host}:{$port}" : "tcp://{$host}:{$port}";
            $errno = 0;
            $errstr = '';
            $fp = @stream_socket_client($transport, $errno, $errstr, 15, STREAM_CLIENT_CONNECT);
            if (!$fp) {
                throw new \RuntimeException("SMTP 连接失败: {$errstr} ({$errno})");
            }
            stream_set_timeout($fp, 15);

            self::expect($fp, '220');
            $ehloHost = self::ehloHostName($fromMail);
            self::cmd($fp, "EHLO {$ehloHost}", '250');

            // 非隐式 TLS 时尝试 STARTTLS（与 nodemailer secure:false 默认升级行为一致）
            if (!$secure) {
                self::cmd($fp, 'STARTTLS', '220');
                if (!@stream_socket_enable_crypto($fp, true, STREAM_CRYPTO_METHOD_TLS_CLIENT)) {
                    throw new \RuntimeException('STARTTLS 加密协商失败');
                }
                self::cmd($fp, "EHLO {$ehloHost}", '250');
            }

            // AUTH LOGIN（base64 用户名/密码）
            self::cmd($fp, 'AUTH LOGIN', '334');
            self::cmd($fp, base64_encode((string) $account->username), '334');
            self::cmd($fp, base64_encode((string) $account->password), '235');

            self::cmd($fp, "MAIL FROM:<{$fromMail}>", '250');
            self::cmd($fp, "RCPT TO:<{$to}>", '250');
            self::cmd($fp, 'DATA', '354');

            $message = self::buildMessage($from, $to, $subject, $html);
            self::cmd($fp, $message . "\r\n.", '250');
            self::cmd($fp, 'QUIT', '221');
            fclose($fp);

            return ['success' => true];
        } catch (\Throwable $e) {
            // 打印完整堆栈（对齐 console.error(e)），错误信息捕获进结果不抛出
            Logger::error('mail', (string) $e);
            return ['success' => false, 'error' => $e->getMessage()];
        }
    }

    // 组装 RFC822 邮件：HTML 正文，UTF-8，主题/昵称做 B 编码
    private static function buildMessage(string $from, string $to, string $subject, string $html): string
    {
        $headers = [
            'From: ' . self::encodeHeaderAddress($from),
            'To: <' . $to . '>',
            'Subject: =?UTF-8?B?' . base64_encode($subject) . '?=',
            'MIME-Version: 1.0',
            'Content-Type: text/html; charset=UTF-8',
            'Content-Transfer-Encoding: base64',
            'Date: ' . gmdate('D, d M Y H:i:s') . ' +0000',
        ];
        // 正文 base64 折行（RFC 每行 ≤76），点开头行无需转义（DATA 仅末行单点结束）
        $body = chunk_split(base64_encode($html), 76, "\r\n");
        return implode("\r\n", $headers) . "\r\n\r\n" . $body;
    }

    // From 头含昵称时对昵称做 B 编码："昵称" <mail> -> =?UTF-8?B?..?= <mail>
    private static function encodeHeaderAddress(string $from): string
    {
        if (preg_match('/^"(.*)" <(.+)>$/', $from, $m)) {
            return '=?UTF-8?B?' . base64_encode($m[1]) . '?= <' . $m[2] . '>';
        }
        return '<' . $from . '>';
    }

    // EHLO 主机名：取发件邮箱 @ 后域名，缺省 localhost
    private static function ehloHostName(string $mail): string
    {
        $at = strrchr($mail, '@');
        return $at ? substr($at, 1) : 'localhost';
    }

    // 发命令并校验响应码
    private static function cmd($fp, string $command, string $expectCode): void
    {
        fwrite($fp, $command . "\r\n");
        self::expect($fp, $expectCode);
    }

    // 读多行响应（处理 "250-" 续行），校验首段响应码
    private static function expect($fp, string $expectCode): void
    {
        $line = '';
        do {
            $line = fgets($fp, 1024);
            if ($line === false) {
                throw new \RuntimeException('SMTP 读取响应超时或连接中断');
            }
        } while (strlen($line) >= 4 && $line[3] === '-');
        $code = substr($line, 0, 3);
        if ($code !== $expectCode) {
            throw new \RuntimeException('SMTP 响应异常，期望 ' . $expectCode . ' 实际: ' . trim($line));
        }
    }
}
