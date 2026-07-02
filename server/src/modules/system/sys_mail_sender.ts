import { optionalRequire } from 'src/common/optional_require'
import { SysMailAccount } from './system.entities'

// 邮件发送，等价芋道 MailSendClient；走 nodemailer（可选依赖，发邮件时才加载）

export interface MailSendResult {
  success: boolean
  error?: string
}

export const sendMail = async (account: SysMailAccount, to: string, subject: string, html: string, nickname?: string): Promise<MailSendResult> => {
  try {
    const nodemailer = optionalRequire('nodemailer')
    const transporter = nodemailer.createTransport({
      host: account.host,
      port: account.port,
      secure: account.ssl === '1',
      auth: { user: account.username, pass: account.password },
    })
    const from = nickname ? `"${nickname}" <${account.mail}>` : account.mail
    await transporter.sendMail({ from, to, subject, html })
    return { success: true }
  } catch (e) {
    console.error(e)
    return { success: false, error: String(e?.message ?? e) }
  }
}
