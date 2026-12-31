import { LogLevel } from '@nestjs/common'
import { NestFactory } from '@nestjs/core'
import { SwaggerModule, DocumentBuilder } from '@nestjs/swagger'
import { NestExpressApplication } from '@nestjs/platform-express'
import { join } from 'path'
import * as fs from 'fs'
import * as kleur from 'kleur'
// import * as history from 'connect-history-api-fallback'
import helmet from 'helmet'
import * as dotenv from 'dotenv'

const { NODE_ENV } = process.env
const envFile = `.env${NODE_ENV ? `.${NODE_ENV}` : ''}`
dotenv.config({ path: envFile })

import { env, formatBizTime } from 'src/common/env'
import { CustomLogger } from 'src/common/custom_logger'
import { getLogModeSummary } from 'src/common/http_logger'
import { getLocalIpAddresses } from 'src/common/utils'
import * as express from 'express'
import { ApiAccessService } from 'src/modules/monitor/api_observability/api_access.service'
import { requestTraceMiddleware } from 'src/common/request_trace'
import { FrontendObservabilityService } from 'src/modules/monitor/frontend_observability.service'
import { frontendTelemetryBodyParser, frontendTelemetryCors } from 'src/modules/monitor/frontend_observability.controller'
import { AppModule } from './app.module'

const resolveLogLevels = (level: string): LogLevel[] => {
  const normalized = level.trim().toLowerCase()
  if (normalized === 'verbose') return ['verbose', 'debug', 'log', 'warn', 'error', 'fatal']
  if (normalized === 'debug') return ['debug', 'log', 'warn', 'error', 'fatal']
  if (normalized === 'log') return ['log', 'warn', 'error', 'fatal']
  if (normalized === 'warn') return ['warn', 'error', 'fatal']
  if (normalized === 'error') return ['error', 'fatal']
  if (normalized === 'fatal') return ['fatal']
  return ['log', 'warn', 'error', 'fatal']
}

async function bootstrap() {
  // 运行端口

  const port = env.serverPort
  // Api 前缀
  const globalPrefix = env.apiGlobalPrefix
  // 本机 ipv4 地址
  const localIpAddresses = getLocalIpAddresses()
  const primaryLocalIp = localIpAddresses[0] || '127.0.0.1'

  // CORS：dev 反射任意 Origin 便于本地联调；非 dev 仅放行 CORS_ORIGINS 显式配置的 Origin
  // （未配置则不放行任何跨域 Origin，避免反射任意 Origin + 凭据的不安全默认）
  const corsOptions = { ...(env.isDev ? {} : { origin: env.corsOrigins, credentials: true }), exposedHeaders: ['X-Request-Id', 'Server-Timing'] }

  // 日志级别阈值：debug => debug/log/warn/error/fatal；warn => warn/error/fatal
  const logLevels: LogLevel[] = resolveLogLevels(env.logLevel)
  const bootstrapLogger = new CustomLogger('App', { logLevels })

  // 应用程序实例
  const app = await NestFactory.create<NestExpressApplication>(AppModule, {
    bodyParser: false,
    logger: new CustomLogger('App', { logLevels }),
  })

  // 启用优雅关闭钩子（NestJS 会自动监听 SIGINT/SIGTERM 并触发生命周期钩子）
  app.enableShutdownHooks()
  app.set('trust proxy', env.trustedProxyRanges)
  // Include collector CORS rejections in the existing request trace/access log.
  app.use(requestTraceMiddleware)
  app.use(app.get(ApiAccessService).middleware())
  app.use(frontendTelemetryCors(app.get(FrontendObservabilityService), globalPrefix))
  app.enableCors((request, callback) => {
    const pathname = String(request.url).split('?')[0]
    const telemetry = ['POST', 'OPTIONS'].includes(request.method) && [globalPrefix, '/api', '/api-go', '/api-nest'].some(prefix => pathname === '/' + String(prefix).replace(/^\/+|\/+$/g, '') + '/monitor/frontend/events')
    callback(null, telemetry ? { origin: false } : corsOptions)
  })

  app.use('/' + String(globalPrefix).replace(/^\/+|\/+$/g, '') + '/monitor/frontend/events', frontendTelemetryBodyParser)
  app.use('/' + String(globalPrefix).replace(/^\/+|\/+$/g, '') + '/monitor/errors/client-events', express.json({ limit: '512kb' }))
  app.use(express.json({ limit: '50mb' }))
  app.use(express.urlencoded({ limit: '50mb', extended: true }))

  // 全局请求追踪（诊断用，REQUEST_TRACE=true 启用）
  if (env.requestTrace) {
    let reqSeq = 0
    let activeRequests = 0
    app.use((req: any, res: any, next: any) => {
      const seq = ++reqSeq
      activeRequests++
      const start = performance.now()
      bootstrapLogger.log(`[REQ-IN] #${seq} ${req.method} ${req.url} (active: ${activeRequests})`)
      let counted = true
      const dec = () => { if (counted) { counted = false; activeRequests-- } }
      const finish = () => {
        dec()
        bootstrapLogger.log(`[REQ-OUT] #${seq} ${req.method} ${req.url} status=${res.statusCode} ${(performance.now() - start).toFixed(1)}ms (active: ${activeRequests})`)
      }
      res.on('finish', finish)
      res.on('close', dec)
      next()
    })
    bootstrapLogger.log('[RequestTrace] 已启用，移除 REQUEST_TRACE=true 可关闭')
  }

  // 拦截不支持的 Content-Encoding（express body parser 只支持 identity/gzip/deflate/br）
  const SUPPORTED_ENCODINGS = new Set(['identity', 'gzip', 'deflate', 'br'])
  app.use((req: any, res: any, next: any) => {
    const encoding = (req.headers['content-encoding'] || 'identity').toLowerCase().trim()
    if (!SUPPORTED_ENCODINGS.has(encoding)) {
      return res.status(415).json({
        error: { message: `Unsupported Content-Encoding: ${encoding}`, type: 'invalid_request_error' },
      })
    }
    next()
  })

  // 设置全局请求前缀
  app.setGlobalPrefix(globalPrefix)
  /* 设置 HTTP 标头来帮助保护应用免受一些众所周知的 Web 漏洞的影响 */
  app.use(
    helmet({
      contentSecurityPolicy: false, // 取消https强制转换
    }),
  )

  /* 启动 vue 的 history模式 */
  // app.use(
  //   history({
  //     rewrites: [
  //       {
  //         from: /^\/swagger-ui\/.*$/,
  //         to: function (context) {
  //           return context.parsedUrl.pathname
  //         },
  //       },
  //     ],
  //   }),
  // )

  /* 配置静态资源目录 */
  app.useStaticAssets(join(__dirname, '../public'))
  /* 配置上传文件目录为 资源目录 */
  if (env.uploadPath) {
    // 上传文件与后台同源：nosniff 防 MIME 嗅探，CSP sandbox 使 HTML/SVG 被沙箱化(脚本不执行)中和同源 XSS，
    // 图片经 <img> 引用不受影响。更强隔离应在部署层用独立静态域名 + 强制下载头
    app.useStaticAssets(env.uploadPath, {
      prefix: '/upload',
      setHeaders: (res: any) => {
        res.setHeader('X-Content-Type-Options', 'nosniff')
        res.setHeader('Content-Security-Policy', "sandbox; default-src 'none'; img-src 'self'")
      },
    })
  }

  // 管理面板静态资源：独立 web 目录(与 public/upload 解耦)；未打包前端时仅含占位文件
  app.useStaticAssets(join(__dirname, '../web'))
  // MPA history 回退：/admin* → admin.html，其余 → index.html；仅当打包了前端时生效，纯 API 镜像自动 no-op
  const webDir = join(__dirname, '../web')
  const clientIndex = join(webDir, 'index.html')
  const adminIndex = join(webDir, 'admin.html')
  if (fs.existsSync(clientIndex)) {
    app.use((req: any, res: any, next: any) => {
      if (req.method !== 'GET') return next()
      if (req.path.startsWith(globalPrefix) || req.path.startsWith('/upload') || req.path.startsWith('/swagger-ui')) return next()
      if (req.path.includes('.')) return next()
      if (!req.headers.accept?.includes('text/html')) return next()
      res.sendFile(/^\/admin(\/|$)/.test(req.path) && fs.existsSync(adminIndex) ? adminIndex : clientIndex)
    })
  }

  // 文档提示
  let docTips = ''
  if (env.isOpenDoc) {
    // /swagger-ui（无尾斜杠）重定向到 /swagger-ui/
    app.use('/swagger-ui', (req: any, res: any, next: any) => {
      if (req.originalUrl === '/swagger-ui') {
        return res.redirect(302, '/swagger-ui/')
      }
      next()
    })

    const options = new DocumentBuilder()
      .setTitle('Origin server')
      .setDescription('Origin server swagger ui')
      .setVersion('1.0')
      .setTermsOfService('https://docs.nestjs.cn/8/introduction')
      .addBearerAuth()
      .build()
    const document = SwaggerModule.createDocument(app, options)
    SwaggerModule.setup('swagger-ui', app, document)

    docTips = `Docs running at:
     - Local:   ${kleur.green(`http://localhost:${port}/swagger-ui/`)}
     - Network: ${kleur.green(`http://${primaryLocalIp}:${port}/swagger-ui/`)}`
  }
  // 启动信息
  const runningInfo = `
     ${kleur.cyan(`[PID ${process.pid}]`)} App running at:
     - APP_ENV:  ${kleur.green(env.appEnv || '')}
     - Locale:   ${kleur.green(new Date().toString())}
     - 业务时区: ${kleur.yellow(formatBizTime())}
     - 日志模式: ${kleur.cyan(getLogModeSummary())}
     - Local:    ${kleur.green(`http://localhost:${port}${globalPrefix}/`)}
     - Network:  ${kleur.green(`http://${primaryLocalIp}:${port}${globalPrefix}/`)}
     ${docTips}
     `

  // 启动服务
  await app.listen(port, '0.0.0.0', () => {
    bootstrapLogger.log(runningInfo)
  })

  // 防止 Nginx/ALB keep-alive 比 Node 短导致 502：Node 默认 5s，反代通常 60-75s
  const server = app.getHttpServer()
  server.keepAliveTimeout = 75_000
  server.headersTimeout = 80_000

  // 原生 WebSocket（可选）：装 ws + 设 WEBSOCKET_ENABLE=true
  // 动态 import：未启用时不加载 ws，避免成为硬依赖
  if (env.websocketEnable) {
    try {
      const { WebsocketService } = await import('./modules/infra/websocket.service')
      await app.get(WebsocketService).init(app.getHttpServer())
      bootstrapLogger.log('[WebSocket] 原生 ws 已挂载于 /ws')
    } catch (e) {
      const detail = e instanceof Error ? (e.stack || e.message) : String(e)
      bootstrapLogger.error(`[WebSocket] 启用失败（确认已装 ws）\n${detail}`)
    }
  }
}

bootstrap()
