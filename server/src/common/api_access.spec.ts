import * as access from './api_access'

describe('API access classification', () => {
  afterEach(() => access.applyApiAccessConfig(access.defaultApiAccessConfig(), '/api'))

  it('normalizes configured prefixes and matches route templates and wildcard exemptions', () => {
    access.applyApiAccessConfig({ enabled: true, thresholdMs: 10, ignoreStreams: false, exemptions: [
      { method: 'GET', path: '/nodes/:nodeId/status' }, { method: '*', path: '/jobs/*/logs*' },
    ] }, '/custom-api')
    expect(access.apiAccessPath('/custom-api/nodes/7/status?token=secret')).toBe('/nodes/7/status')
    expect(access.classifyApiAccess('GET', '/nodes/7/status', access.apiAccessMatchedRoute('/nodes/:nodeId/status'), 100, false).slow).toBe(false)
    expect(access.classifyApiAccess('POST', '/jobs/7/logs/tail', '/jobs/:id/logs/tail', 100, false).slow).toBe(false)
    expect(access.classifyApiAccess('POST', '/nodes/7/status', '/nodes/:id/status', 10, false).slow).toBe(true)
    expect(access.classifyApiAccess('POST', '/nodes/7/status', '/nodes/:id/status', 9, false).slow).toBe(false)
  })

  it('preserves explicit false and empty overrides and rejects zero thresholds', () => {
    const config = access.applyApiAccessConfig({ enabled: false, thresholdMs: 1, ignoreStreams: false, exemptions: [] }, '/api')
    expect(config).toEqual({ enabled: false, thresholdMs: 1, ignoreStreams: false, exemptions: [] })
    expect(access.classifyApiAccess('GET', '/slow', '/slow', 100, true).slow).toBe(false)
    expect(() => access.validateApiAccessConfig({ ...config, thresholdMs: 0 })).toThrow()
    access.applyApiAccessConfig({ ...config, enabled: true, ignoreStreams: true }, '/api')
    expect(access.classifyApiAccess('GET', '/stream', '/stream', 100, true)).toEqual({ slow: false, exemption: 'stream' })
  })

  it('caps UTF-8 without splitting multi-byte characters', () => {
    expect(access.apiAccessText('节点状态', 7)).toBe('节点')
    expect(Buffer.byteLength(access.apiAccessText('节点'.repeat(100), 128))).toBeLessThanOrEqual(128)
  })
})
