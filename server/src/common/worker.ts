import * as os from 'os'

// Worker 标识 — 跨语言 worker 注册表契约(qadmin:workers)的本端身份
// 对齐 Go 端 {pid}_go 格式: NestJS 用 {pid}_nestjs, lang 标识 'nestjs'(dashboard 据 lang 判断是否展示 heap/EL/GC)
export const WORKER_LANG = 'nestjs'
export const WORKER_ID = `${process.pid}_${WORKER_LANG}`
export const WORKER_HOSTNAME = os.hostname()
