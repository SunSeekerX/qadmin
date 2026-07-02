import { Request } from 'express'

// 取客户端真实 IP：优先 X-Forwarded-For（经 nginx 反代），回退 socket 远端地址，去掉 IPv4-mapped 前缀
export const getReqIP = (req: Request): string =>
  ((req.headers['x-forwarded-for'] as string) || req.socket.remoteAddress || '').replace('::ffff:', '')
