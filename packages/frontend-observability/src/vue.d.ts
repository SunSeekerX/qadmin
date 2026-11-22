import type { FrontendObservability, MetricContext } from './index.js'

// Structural types keep Vue optional and avoid installing another framework runtime.
export interface VueRoute { path: string; matched?: Array<{ path: string }> }
export interface VueObservabilityOptions {
  app: { config: { performance: boolean }; mixin(hooks: object): unknown }
  router: {
    currentRoute: { value: VueRoute }
    beforeEach(callback: (to: VueRoute) => void): () => void
    afterEach(callback: (to: VueRoute, from: VueRoute, failure?: unknown) => void): () => void
    onError(callback: (error: unknown) => void): () => void
  }
  sdk: FrontendObservability
  development?: boolean
  nextTick: () => Promise<unknown>
  ignoredComponents?: string[]
}
export declare const installVueObservability: (options: VueObservabilityOptions) => {
  markRouteReady(route?: string | VueRoute, extra?: MetricContext): Promise<boolean>
  measureAction<T>(name: string, fn: () => T | Promise<T>, context?: MetricContext): Promise<T>
  setDebug(enabled: boolean): void
  measureDom(): number | null
  dispose(): void
}
