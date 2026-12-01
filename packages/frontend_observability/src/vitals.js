import { onCLS, onFCP, onINP, onLCP, onTTFB } from 'web-vitals/attribution'

const subscribers = new Set()
let installed = false

// web-vitals observers have page lifecycle ownership, not a public disconnect API.
// Register once per module; SDK disposal removes callbacks without accumulating observers.
export const subscribeVitals = (listener, onRestore) => {
  const subscription = { listener, onRestore }
  subscribers.add(subscription)
  if (!installed) {
    installed = true
    // TTFB reports synchronously during pageshow capture. Register before the library,
    // including for SDK instances created later, while other vitals report after rAF.
    addEventListener('pageshow', event => {
      if (event.persisted) for (const subscriber of subscribers) subscriber.onRestore?.()
    }, true)
    const report = metric => { for (const subscriber of subscribers) subscriber.listener(metric) }
    for (const observe of [onCLS, onFCP, onINP, onLCP, onTTFB]) observe(report, { reportAllChanges: true })
  }
  return () => subscribers.delete(subscription)
}
