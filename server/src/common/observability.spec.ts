import * as observation from './observability'

describe('global error identities', () => {
  it('groups the same error across trace IDs, numeric resource IDs and API prefixes', () => {
    const fingerprint = (path: string, message: string) => observation.observabilityFingerprint('backend', 'api_error', 'get', path, 500, 500, message, 'Error\n at sameHandler')
    expect(fingerprint('/api/nodes/12', 'failed (trace: first)')).toBe(fingerprint('/nodes/99', 'failed (trace: second)'))
    expect(fingerprint('/api/nodes/12', 'failed')).not.toBe(fingerprint('/api/nodes/12', 'different'))
  })

  it('keeps errors in explicit categories and strips request secrets from paths', () => {
    expect(observation.observabilityCategory('api_error', 200, 601, 'denied')).toBe('access')
    expect(observation.observabilityCategory('api_error', 503, 503, 'offline')).toBe('environment')
    expect(observation.observabilityCategory('layout_warning', 0, 0, 'ResizeObserver loop')).toBe('layout')
    expect(observation.observabilityCategory('vue_error', 0, 0, 'boom')).toBe('application')
    expect(observation.observabilityPath('https://site.invalid/a?token=secret#fragment')).toBe('/a')
  })

  it('deduplicates event IDs while preserving distinct requests from the same session', () => {
    expect(observation.observabilityEventHash({ eventId: 'same', sessionId: 'one' })).toBe(observation.observabilityEventHash({ eventId: 'same', sessionId: 'two' }))
    expect(observation.observabilityEventHash({ sessionId: 'one', clientRequestId: 'first' })).not.toBe(observation.observabilityEventHash({ sessionId: 'one', clientRequestId: 'second' }))
    expect(observation.observabilityEventHash({})).toBe('')
  })
})
