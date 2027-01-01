import { Logger } from '@nestjs/common'
import * as net from 'node:net'
import * as tls from 'node:tls'
import { SocksClient, SocksClientOptions } from 'socks'

import { connectSocksThroughTls } from './shared'
import type { ProxyPool } from './proxy.entities'
import {
  buildStressAgent,
  classifyError,
  doRequest,
  downloadFull,
  httpRequest,
  LatencyCollector,
  round2,
  runConcurrent,
  runForDuration,
  type DNSLeakResult,
  type HandshakeBreakdown,
  type IPRotationResult,
  type KeepAliveResult,
  type ProgressCallback,
  type ReuseTestResult,
  type StepResult,
  type StressTestRequest,
  type StressTestResult,
} from './proxy_stress_types'

// ========== 定量模式 ==========

export const runCountMode = async (
  proxy: ProxyPool,
  req: StressTestRequest,
  signal: AbortSignal,
  onProgress: ProgressCallback,
): Promise<StressTestResult> => {
  const agent = buildStressAgent(proxy.url)
  const collector = new LatencyCollector()
  const startMs = Date.now()
  const progressTimer = setInterval(() => {
    if (!signal.aborted) onProgress(collector.snapshot(startMs, req.totalCount, req.concurrency))
  }, 1000)
  await runConcurrent(req.totalCount, req.concurrency, () => doRequest(req.method, req.targetUrl, agent, req.timeoutSec * 1000, collector, signal), signal)
  clearInterval(progressTimer)
  agent.destroy()
  return collector.buildResult(Date.now() - startMs, req.concurrency)
}

// ========== 定时模式 ==========

export const runDurationMode = async (
  proxy: ProxyPool,
  req: StressTestRequest,
  signal: AbortSignal,
  onProgress: ProgressCallback,
): Promise<StressTestResult> => {
  const agent = buildStressAgent(proxy.url)
  const collector = new LatencyCollector()
  const startMs = Date.now()
  const progressTimer = setInterval(() => {
    if (!signal.aborted) onProgress(collector.snapshot(startMs, 0, req.concurrency))
  }, 1000)
  await runForDuration(req.durationSec * 1000, req.concurrency, () => doRequest(req.method, req.targetUrl, agent, req.timeoutSec * 1000, collector, signal), signal)
  clearInterval(progressTimer)
  agent.destroy()
  return collector.buildResult(Date.now() - startMs, req.concurrency)
}

// ========== 阶梯模式 ==========

export const runStepMode = async (
  proxy: ProxyPool,
  req: StressTestRequest,
  signal: AbortSignal,
  onProgress: ProgressCallback,
  logger: Logger,
): Promise<StressTestResult> => {
  const agent = buildStressAgent(proxy.url)
  const allCollector = new LatencyCollector()
  const totalStartMs = Date.now()
  const stepResults: StepResult[] = []

  for (const concurrency of req.steps) {
    if (concurrency < 1 || signal.aborted) continue
    const stepCollector = new LatencyCollector()
    const stepStartMs = Date.now()
    logger.log(`阶梯压测: 代理=${proxy.name} 并发=${concurrency} 持续=${req.stepSeconds}s`)
    const progressTimer = setInterval(() => {
      if (!signal.aborted) { const snap = stepCollector.snapshot(stepStartMs, 0, concurrency); snap.type = 'progress'; onProgress(snap) }
    }, 1000)
    await runForDuration(req.stepSeconds * 1000, concurrency, () => doRequest(req.method, req.targetUrl, agent, req.timeoutSec * 1000, stepCollector, signal), signal)
    clearInterval(progressTimer)
    const stepRes = stepCollector.buildStepResult(Date.now() - stepStartMs, concurrency)
    stepResults.push(stepRes)
    allCollector.merge(stepCollector)
    onProgress({ type: 'step_complete', data: stepRes })
  }

  agent.destroy()
  const finalConcurrency = stepResults.length > 0 ? stepResults[stepResults.length - 1].concurrency : 0
  const result = allCollector.buildResult(Date.now() - totalStartMs, finalConcurrency)
  result.steps = stepResults
  return result
}

// ========== 探索模式 ==========

export const runExploreMode = async (
  proxy: ProxyPool,
  req: StressTestRequest,
  signal: AbortSignal,
  onProgress: ProgressCallback,
  logger: Logger,
): Promise<StressTestResult> => {
  const agent = buildStressAgent(proxy.url)
  const allCollector = new LatencyCollector()
  const totalStartMs = Date.now()
  const stepResults: StepResult[] = []
  let maxConcurrency = 0
  const deadline = Date.now() + req.durationSec * 1000

  let concurrency = 5
  while (!signal.aborted && Date.now() < deadline) {
    const stepCollector = new LatencyCollector()
    const stepStartMs = Date.now()
    logger.log(`探索模式: 代理=${proxy.name} 并发=${concurrency}`)
    const remainMs = Math.min(req.stepSeconds * 1000, deadline - Date.now())
    if (remainMs <= 0) break
    const progressTimer = setInterval(() => {
      if (!signal.aborted) { const snap = stepCollector.snapshot(stepStartMs, 0, concurrency); snap.type = 'progress'; onProgress(snap) }
    }, 1000)
    await runForDuration(remainMs, concurrency, () => doRequest(req.method, req.targetUrl, agent, req.timeoutSec * 1000, stepCollector, signal), signal)
    clearInterval(progressTimer)
    const stepRes = stepCollector.buildStepResult(Date.now() - stepStartMs, concurrency)
    stepResults.push(stepRes)
    allCollector.merge(stepCollector)
    onProgress({ type: 'step_complete', data: stepRes })

    if (stepRes.errorRate > req.errorThreshold || stepRes.latencyP95 > req.latencyThreshold) {
      logger.log(`探索模式停止: 并发=${concurrency} 错误率=${stepRes.errorRate}% P95=${stepRes.latencyP95}ms`)
      break
    }
    maxConcurrency = concurrency
    concurrency *= 2
  }

  agent.destroy()
  const finalConcurrency = maxConcurrency || (stepResults.length > 0 ? stepResults[0].concurrency : 0)
  const result = allCollector.buildResult(Date.now() - totalStartMs, finalConcurrency)
  result.steps = stepResults
  result.maxConcurrency = maxConcurrency
  return result
}

// ========== 带宽模式 ==========

export const runBandwidthMode = async (
  proxy: ProxyPool,
  req: StressTestRequest,
  signal: AbortSignal,
  onProgress: ProgressCallback,
): Promise<StressTestResult> => {
  const timeoutMs = Math.max(req.timeoutSec * 1000, 60000)
  const agent = buildStressAgent(proxy.url)
  const collector = new LatencyCollector()
  const speeds: number[] = []
  let totalBytes = 0, totalTimeMs = 0
  const startMs = Date.now()

  for (let i = 0; i < req.bandwidthSamples && !signal.aborted; i++) {
    const dlStart = Date.now()
    try {
      const { bytes, timeMs } = await downloadFull(req.bandwidthUrl, agent, timeoutMs, signal)
      collector.recordSuccess(timeMs)
      totalBytes += bytes
      totalTimeMs += timeMs
      if (timeMs > 0) speeds.push((bytes * 8) / (timeMs / 1000) / 1_000_000)
    } catch (err: any) {
      if (signal.aborted) break
      collector.recordError(classifyError(err), Date.now() - dlStart)
    }
    onProgress({ type: 'progress', completed: i + 1, total: req.bandwidthSamples, elapsedMs: Date.now() - startMs })
  }

  agent.destroy()
  const result = collector.buildResult(Date.now() - startMs, 1)
  if (speeds.length > 0) {
    const sum = speeds.reduce((s, v) => s + v, 0)
    const avg = sum / speeds.length
    let minS = speeds[0], maxS = speeds[0]
    for (const sp of speeds) { if (sp < minS) minS = sp; if (sp > maxS) maxS = sp }
    let variance = 0
    for (const sp of speeds) { const diff = sp - avg; variance += diff * diff }
    result.bandwidth = {
      downloadBytes: totalBytes, downloadTimeMs: totalTimeMs,
      speedBytesPerSec: totalTimeMs > 0 ? Math.round((totalBytes * 1000) / totalTimeMs) : 0,
      speedMbps: round2(avg), samples: speeds.length,
      speedMinMbps: round2(minS), speedMaxMbps: round2(maxS), speedAvgMbps: round2(avg),
      speedStdDevMbps: round2(Math.sqrt(variance / speeds.length)),
    }
  }
  return result
}

// ========== SOCKS 诊断模式 ==========

const measureHandshake = async (proxyU: URL, req: StressTestRequest, signal: AbortSignal, logger: Logger): Promise<HandshakeBreakdown> => {
  let tcpTotal = 0, socksTotal = 0, tlsTotal = 0, fbTotal = 0, samples = 0
  const targetHost = 'www.google.com'
  const proxyHost = proxyU.hostname
  const proxyPort = parseInt(proxyU.port) || 1080
  const useTls = proxyU.protocol === 'socks5+tls:'

  for (let i = 0; i < req.socksSamples && !signal.aborted; i++) {
    try {
      const tcpStart = Date.now()
      const baseConn: net.Socket = useTls
        ? await new Promise<tls.TLSSocket>((resolve, reject) => {
            const s = tls.connect(proxyPort, proxyHost, { servername: proxyHost, rejectUnauthorized: false }, () => resolve(s))
            s.on('error', reject)
            setTimeout(() => { s.destroy(); reject(new Error('tls-to-proxy timeout')) }, 10000)
          })
        : await new Promise<net.Socket>((resolve, reject) => {
            const socket = net.createConnection({ host: proxyHost, port: proxyPort, timeout: 10000 }, () => resolve(socket))
            socket.on('error', reject)
            socket.on('timeout', () => { socket.destroy(); reject(new Error('tcp timeout')) })
          })
      const tcpMs = Date.now() - tcpStart

      const socksStart = Date.now()
      const socksOpts: SocksClientOptions = {
        existing_socket: baseConn,
        proxy: { host: proxyHost, port: proxyPort, type: 5, userId: proxyU.username ? decodeURIComponent(proxyU.username) : undefined, password: proxyU.password ? decodeURIComponent(proxyU.password) : undefined },
        command: 'connect', destination: { host: targetHost, port: 443 }, timeout: 10000,
      }
      const { socket: socksSocket } = await SocksClient.createConnection(socksOpts)
      const socksMs = Date.now() - socksStart

      const tlsStart = Date.now()
      const tlsSocket = await new Promise<tls.TLSSocket>((resolve, reject) => {
        const s = tls.connect({ socket: socksSocket, servername: targetHost }, () => resolve(s))
        s.on('error', reject)
      })
      const tlsMs = Date.now() - tlsStart

      const fbStart = Date.now()
      tlsSocket.write(`HEAD / HTTP/1.1\r\nHost: ${targetHost}\r\nConnection: close\r\n\r\n`)
      const fbMs = await new Promise<number>((resolve, reject) => {
        const timer = setTimeout(() => reject(new Error('first byte timeout')), 10000)
        tlsSocket.once('data', () => { clearTimeout(timer); resolve(Date.now() - fbStart) })
        tlsSocket.once('error', (e) => { clearTimeout(timer); reject(e) })
      })
      tlsSocket.destroy()

      tcpTotal += tcpMs; socksTotal += socksMs; tlsTotal += tlsMs; fbTotal += fbMs; samples++
    } catch (e) {
      logger.debug(`握手测量样本 ${i} 失败: ${(e as Error).message}`)
    }
  }

  if (samples === 0) return { tcpConnectMs: 0, socksHandshakeMs: 0, tlsHandshakeMs: 0, firstByteMs: 0, totalMs: 0, samples: 0 }
  return {
    tcpConnectMs: Math.round(tcpTotal / samples), socksHandshakeMs: Math.round(socksTotal / samples),
    tlsHandshakeMs: Math.round(tlsTotal / samples), firstByteMs: Math.round(fbTotal / samples),
    totalMs: Math.round((tcpTotal + socksTotal + tlsTotal + fbTotal) / samples), samples,
  }
}

const measureIPRotation = async (proxyUrl: string, req: StressTestRequest, signal: AbortSignal, logger: Logger): Promise<IPRotationResult> => {
  const agent = buildStressAgent(proxyUrl)
  const ipDist: Record<string, number> = {}
  let samples = 0

  for (let i = 0; i < req.socksSamples * 2 && !signal.aborted; i++) {
    try {
      const { body } = await httpRequest('GET', 'http://ip-api.com/json/?fields=query', agent, 10000, signal)
      const data = JSON.parse(body)
      if (data.query) { ipDist[data.query] = (ipDist[data.query] ?? 0) + 1; samples++ }
    } catch (e) {
      logger.debug(`IP 轮转检测请求失败: ${(e as Error).message}`)
    }
    await new Promise(r => setTimeout(r, 200))
  }

  agent.destroy()
  const uniqueIps = Object.keys(ipDist)
  return { uniqueIps, ipCount: uniqueIps.length, ipDist, samples }
}

const measureDNSLeak = async (proxyUrl: string, logger: Logger): Promise<DNSLeakResult> => {
  const proxyU = new URL(proxyUrl)
  const proxyScheme = proxyU.protocol.replace(':', '').toLowerCase()
  const result: DNSLeakResult = { proxyScheme, tunnelReachable: false, proxyDnsWorks: false, localResolverIp: '', explanation: '' }

  const proxyHost = proxyU.hostname
  const proxyPort = parseInt(proxyU.port) || 1080
  const useTls = proxyU.protocol === 'socks5+tls:'
  const socksConnect = (destination: { host: string; port: number }) =>
    useTls
      ? connectSocksThroughTls(proxyU, destination, 10000)
      : SocksClient.createConnection({
          proxy: { host: proxyHost, port: proxyPort, type: 5, userId: proxyU.username ? decodeURIComponent(proxyU.username) : undefined, password: proxyU.password ? decodeURIComponent(proxyU.password) : undefined },
          command: 'connect', destination, timeout: 10000,
        }).then(({ socket }) => socket)

  try {
    const socket = await socksConnect({ host: '1.1.1.1', port: 443 })
    socket.destroy()
    result.tunnelReachable = true
  } catch (e) {
    logger.debug(`SOCKS5 隧道测试失败 (CONNECT IP:port): ${(e as Error).message}`)
  }

  try {
    const dnsSocket = await socksConnect({ host: 'www.google.com', port: 443 })
    dnsSocket.destroy()
    result.proxyDnsWorks = true
  } catch (e) {
    logger.debug(`SOCKS5 DNS CONNECT 测试失败 (域名目标): ${(e as Error).message}`)
  }

  const { promises: dns } = await import('node:dns')
  try {
    const txtRecords = await dns.resolveTxt('o-o.myaddr.l.google.com')
    if (txtRecords.length > 0) result.localResolverIp = txtRecords[0].join('')
  } catch (e) {
    logger.debug(`本地 DNS 解析器身份查询失败: ${(e as Error).message}`)
  }

  const isRemoteDns = proxyScheme === 'socks5h' || proxyScheme === 'socks5+tls'
  if (isRemoteDns && result.proxyDnsWorks) {
    result.explanation = `代理配置为 ${proxyScheme}，域名 CONNECT 成功，DNS 由代理端解析，本地网络不可见 DNS 查询`
  } else if (isRemoteDns && !result.proxyDnsWorks && result.tunnelReachable) {
    result.explanation = `代理配置为 ${proxyScheme}，IP 隧道可达但域名 CONNECT 失败，可能与代理端 DNS、目标连通性或代理 ACL 策略有关`
  } else if (isRemoteDns && !result.tunnelReachable) {
    result.explanation = `代理配置为 ${proxyScheme}，但 IP 隧道不可达，请检查代理连通性`
  } else if (!isRemoteDns && result.proxyDnsWorks) {
    const resolver = result.localResolverIp ? `（查询经过 ${result.localResolverIp}）` : ''
    result.explanation = `代理配置为 ${proxyScheme}，DNS 由本地解析${resolver}，对本地网络可见。域名 CONNECT 测试成功，该代理支持 SOCKS5h 模式，建议切换为 socks5h:// 以避免 DNS 泄漏`
  } else if (!isRemoteDns && result.tunnelReachable && !result.proxyDnsWorks) {
    result.explanation = `代理配置为 ${proxyScheme}，DNS 由本地解析。IP 隧道可达但域名 CONNECT 失败，可能与代理端 DNS、目标连通性或代理 ACL 策略有关`
  } else {
    result.explanation = `代理配置为 ${proxyScheme}，DNS 由本地解析。IP 隧道不可达，无法测试域名 CONNECT 能力`
  }
  return result
}

const measureKeepAlive = async (proxyU: URL, req: StressTestRequest, signal: AbortSignal): Promise<KeepAliveResult> => {
  const result: KeepAliveResult = { durationSec: req.keepAliveSec, disconnected: false, disconnectAtMs: 0, requestsSent: 0, requestsOk: 0 }
  const proxyHost = proxyU.hostname
  const proxyPort = parseInt(proxyU.port) || 1080
  const targetHost = 'www.google.com'
  const useTls = proxyU.protocol === 'socks5+tls:'

  try {
    const socksSocket = useTls
      ? await connectSocksThroughTls(proxyU, { host: targetHost, port: 443 }, 10000)
      : (await SocksClient.createConnection({
          proxy: { host: proxyHost, port: proxyPort, type: 5, userId: proxyU.username ? decodeURIComponent(proxyU.username) : undefined, password: proxyU.password ? decodeURIComponent(proxyU.password) : undefined },
          command: 'connect', destination: { host: targetHost, port: 443 }, timeout: 10000,
        })).socket
    const tlsSocket = await new Promise<tls.TLSSocket>((resolve, reject) => {
      const s = tls.connect({ socket: socksSocket, servername: targetHost }, () => resolve(s))
      s.on('error', reject)
    })

    const startMs = Date.now()
    const deadlineMs = startMs + req.keepAliveSec * 1000
    while (Date.now() < deadlineMs && !signal.aborted) {
      await new Promise(r => setTimeout(r, 3000))
      if (Date.now() >= deadlineMs || signal.aborted) break
      try {
        tlsSocket.write(`HEAD / HTTP/1.1\r\nHost: ${targetHost}\r\n\r\n`)
        result.requestsSent++
        await new Promise<void>((resolve, reject) => {
          const timer = setTimeout(() => reject(new Error('read timeout')), 5000)
          tlsSocket.once('data', () => { clearTimeout(timer); result.requestsOk++; resolve() })
          tlsSocket.once('error', (e) => { clearTimeout(timer); reject(e) })
        })
      } catch (err: any) {
        result.disconnected = true
        result.disconnectAtMs = Date.now() - startMs
        result.error = err.message
        tlsSocket.destroy()
        return result
      }
    }
    tlsSocket.destroy()
  } catch (err: any) {
    result.error = err.message
  }
  return result
}

const measureReuse = async (proxyUrl: string, req: StressTestRequest, signal: AbortSignal, logger: Logger): Promise<ReuseTestResult> => {
  const timeoutMs = req.timeoutSec * 1000
  const samples = req.socksSamples

  let newConnTotal = 0, newConnSamples = 0
  for (let i = 0; i < samples && !signal.aborted; i++) {
    const agent = buildStressAgent(proxyUrl, false)
    const start = Date.now()
    try {
      await httpRequest('HEAD', 'https://www.google.com', agent, timeoutMs, signal)
      newConnTotal += Date.now() - start
      newConnSamples++
    } catch (e) {
      logger.debug(`连接复用测试(新建)失败: ${(e as Error).message}`)
    }
    agent.destroy()
  }

  let reuseTotal = 0, reuseSamples = 0
  const reuseAgent = buildStressAgent(proxyUrl, true)
  for (let i = 0; i < samples && !signal.aborted; i++) {
    const start = Date.now()
    try {
      await httpRequest('HEAD', 'https://www.google.com', reuseAgent, timeoutMs, signal)
      reuseTotal += Date.now() - start
      reuseSamples++
    } catch (e) {
      logger.debug(`连接复用测试(复用)失败: ${(e as Error).message}`)
    }
  }
  reuseAgent.destroy()

  const result: ReuseTestResult = { newConnAvgMs: 0, reuseAvgMs: 0, speedupPercent: 0, samples }
  if (newConnSamples > 0) result.newConnAvgMs = Math.round(newConnTotal / newConnSamples)
  if (reuseSamples > 0) result.reuseAvgMs = Math.round(reuseTotal / reuseSamples)
  if (result.newConnAvgMs > 0 && result.reuseAvgMs > 0) {
    result.speedupPercent = round2(((result.newConnAvgMs - result.reuseAvgMs) / result.newConnAvgMs) * 100)
  }
  return result
}

export const runSocksDiagMode = async (
  proxy: ProxyPool,
  req: StressTestRequest,
  signal: AbortSignal,
  onProgress: ProgressCallback,
  logger: Logger,
): Promise<StressTestResult> => {
  const u = new URL(proxy.url)
  const scheme = u.protocol.replace(':', '').toLowerCase()
  if (scheme !== 'socks5' && scheme !== 'socks5h' && scheme !== 'socks5+tls') throw new Error(`SOCKS 诊断仅支持 SOCKS5/SOCKS5h/SOCKS5+TLS 代理，当前协议: ${scheme}`)

  const result: StressTestResult = {
    proxyId: 0, proxyName: '', proxyUrl: '', targetUrl: '', mode: 'socks_diag',
    durationMs: 0, concurrency: 0, totalRequests: 0, successCount: 0, failCount: 0, errorRate: 0,
    latencyMin: 0, latencyAvg: 0, latencyP50: 0, latencyP95: 0, latencyP99: 0, latencyMax: 0,
    latencyStdDev: 0, rps: 0, errorBreakdown: {},
    socksDiag: { handshakeBreakdown: null, ipRotation: null, dnsLeak: null, keepAlive: null, reuseTest: null },
  }
  const startMs = Date.now()
  let currentStep = 0
  const report = (msg: string) => {
    currentStep++
    onProgress({ type: 'progress', completed: currentStep, total: 5, elapsedMs: Date.now() - startMs, data: { phase: msg } })
  }

  report('握手延迟拆分')
  if (!signal.aborted) result.socksDiag!.handshakeBreakdown = await measureHandshake(u, req, signal, logger)
  report('IP 轮转检测')
  if (!signal.aborted) result.socksDiag!.ipRotation = await measureIPRotation(proxy.url, req, signal, logger)
  report('DNS 泄漏检测')
  if (!signal.aborted) result.socksDiag!.dnsLeak = await measureDNSLeak(proxy.url, logger)
  report('长连接稳定性')
  if (!signal.aborted) result.socksDiag!.keepAlive = await measureKeepAlive(u, req, signal)
  report('连接复用测试')
  if (!signal.aborted) result.socksDiag!.reuseTest = await measureReuse(proxy.url, req, signal, logger)

  result.durationMs = Date.now() - startMs
  return result
}
