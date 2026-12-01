export type MetricName = 'LCP' | 'INP' | 'CLS' | 'FCP' | 'TTFB' | 'route_ready' | 'action' | 'http' | 'longtask' | 'loaf' | 'dom_nodes' | 'vue_components'
export interface MetricContext {
  id?: string
  occurredAt?: number
  updatedAt?: number
  route?: string
  action?: string
  pageSize?: number
  sampleClass?: 'baseline' | 'diagnostic'
  diagnostic?: boolean
  durationParts?: Record<string, number | undefined>
  attribution?: Record<string, string | number | boolean | undefined>
  requestId?: string
  traceId?: string
  status?: number
}
export interface PerformanceEvent extends MetricContext {
  id: string
  occurredAt: number
  updatedAt: number
  route: string
  action: string
  metric: MetricName
  value: number
  sampleClass: 'baseline' | 'diagnostic'
  sampleRate: number
  pageSize: number
  device: 'desktop' | 'mobile' | 'tablet' | 'unknown'
  browser: string
  capabilities: string[]
}
export interface ComponentDiagnostic {
  name: string
  instances: number
  updates: number
  lastUpdateMs: number
  maxUpdateMs: number
  reason: string
}
export interface DiagnosticSnapshot {
  project: string
  app: string
  environment: string
  release: string
  sessionId: string
  sampled: boolean
  sampleRate: number
  enabled: boolean
  debug: boolean
  route: string
  pageSize: number
  capabilities: string[]
  queueSize: number
  queueBytes: number
  recorded: number
  sent: number
  dropped: number
  transportFailures: number
  diagnosticLimited: number
  recent: PerformanceEvent[]
  components: ComponentDiagnostic[]
  totalComponents: number | null
  totalUpdates: number
  componentOverflow?: number
  domNodes: number | null
  domTruncated?: boolean
}
export interface Measurement {
  end(extra?: MetricContext): boolean
  cancel(): void
}
export interface HttpMeasurement extends MetricContext {
  durationMs: number
  path: string
  method?: string
  phase?: 'complete' | 'headers' | 'error' | 'cancelled'
}
export interface FrontendObservability {
  ready: Promise<boolean>
  record(metric: MetricName, value: number, extra?: MetricContext): boolean
  recordHttp(input: HttpMeasurement): boolean
  startAction(name: string, extra?: MetricContext): Measurement
  startRoute(route: string, extra?: MetricContext): Measurement
  setContext(next: { route?: string; pageSize?: number }): void
  snapshot(): DiagnosticSnapshot
  getContext(): { route: string; pageSize: number }
  subscribe(listener: (snapshot: DiagnosticSnapshot) => void): () => void
  setDebug(enabled: boolean): void
  setDebugState(state: Partial<Pick<DiagnosticSnapshot, 'components' | 'totalComponents' | 'totalUpdates' | 'componentOverflow' | 'domNodes' | 'domTruncated'>>): void
  flush(): Promise<boolean>
  dispose(): void
}
export interface FrontendObservabilityOptions {
  project: string
  app: string
  environment?: string
  release?: string
  route?: string
  endpoint: string | (() => string)
  sampleRate?: number
  debug?: boolean
  enabled?: boolean
  onError?: (error: unknown) => void
  normalizeRequestPath?: (pathname: string, method: string) => string
  vitals?: boolean
}
export declare const normalizeRoute: (value?: string) => string
export declare const stableSample: (sessionId: string, rate: number) => boolean
export declare const createFrontendObservability: (options: FrontendObservabilityOptions) => FrontendObservability
